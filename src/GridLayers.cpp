#include "render/Geometry.h"   // #755 S3
#include <climits>
#include <cmath>
#include "GridLayers.h"
#include "TerminalLayer.h"
#include "PyWrap.h"
#include "McRFPy_Doc.h"
#include "PyGridData.h"
#include "UIGridView.h"
#include "GameEngine.h"
#include "UIEntity.h"
#include "PyColor.h"
#include "PyTexture.h"
#include "PyFOV.h"
#include "PyPositionHelper.h"
#include "PyAnimate.h"   // #701: animate("offset", ...)
#include "PyVector.h"
#include "PyHeightMap.h"
#include "PythonObjectCache.h"
#include <sstream>

// #550: a TerminalLayer's cells are its terminal's. TileLayer's writers, called on one (also
// unbound: mcrfpy.TileLayer.set(term, ...)), do what the TerminalLayer's own methods do.
static bool is_terminal(PyTileLayerObject* self) {
    return PyObject_TypeCheck(reinterpret_cast<PyObject*>(self), &mcrfpydef::PyTerminalLayerType);
}

// #562: a chunk is painted into a transparent RenderTexture with Blend::CachePaint, then
// composited onto the target with Blend::Premultiplied (see Common.h).

// =============================================================================
// HeightMap helper functions for layer operations
// =============================================================================

// Helper to parse a range tuple (min, max) and validate
static bool ParseRange(PyObject* range_obj, float* out_min, float* out_max, const char* arg_name) {
    if (!PyTuple_Check(range_obj) && !PyList_Check(range_obj)) {
        PyErr_Format(PyExc_TypeError, "%s must be a (min, max) tuple or list", arg_name);
        return false;
    }

    PyObject* seq = PySequence_Fast(range_obj, "range must be sequence");
    if (!seq) return false;

    if (PySequence_Fast_GET_SIZE(seq) != 2) {
        Py_DECREF(seq);
        PyErr_Format(PyExc_ValueError, "%s must have exactly 2 elements (min, max)", arg_name);
        return false;
    }

    // New references to both items before converting either: a conversion (__float__) can run
    // user code that mutates the list (#543 class). nan / inf bounds are errors (#540).
    PyObject* lo = PySequence_Fast_GET_ITEM(seq, 0);
    PyObject* hi = PySequence_Fast_GET_ITEM(seq, 1);
    Py_INCREF(lo);
    Py_INCREF(hi);
    Py_DECREF(seq);
    const std::string lo_name = std::string(arg_name) + " min";
    const std::string hi_name = std::string(arg_name) + " max";
    const bool ok = mcrf::to_float(lo, *out_min, lo_name.c_str()) && mcrf::to_float(hi, *out_max, hi_name.c_str());
    Py_DECREF(lo);
    Py_DECREF(hi);
    if (!ok) return false;

    if (*out_min > *out_max) {
        // Build error message manually since PyErr_Format has limited float support
        char buf[256];
        snprintf(buf, sizeof(buf), "%s: min (%.3f) must be <= max (%.3f)",
                 arg_name, *out_min, *out_max);
        PyErr_SetString(PyExc_ValueError, buf);
        return false;
    }

    return true;
}

// Helper to validate HeightMap matches layer dimensions
static bool ValidateHeightMapSize(PyHeightMapObject* hmap, int grid_x, int grid_y) {
    int hmap_width = hmap->heightmap->w;
    int hmap_height = hmap->heightmap->h;

    if (hmap_width != grid_x || hmap_height != grid_y) {
        PyErr_Format(PyExc_ValueError,
                     "HeightMap size (%d, %d) does not match layer size (%d, %d)",
                     hmap_width, hmap_height, grid_x, grid_y);
        return false;
    }
    return true;
}

// Helper to check if an object is a HeightMap
static bool IsHeightMapObject(PyObject* obj, PyHeightMapObject** out_hmap) {
    bool result = PyObject_TypeCheck(obj, &mcrfpydef::PyHeightMapType);

    if (result && out_hmap) {
        *out_hmap = (PyHeightMapObject*)obj;
    }
    return result;
}

// Helper to parse a required color argument. #450: one converter (PyColor::to_color,
// exactly Color(value)); this only adds the argument's name to a None rejection.
static bool ParseColorArg(PyObject* obj, mcrf::Color& out_color, const char* arg_name) {
    if (!obj || obj == Py_None) {
        PyErr_Format(PyExc_TypeError, "%s cannot be None", arg_name);
        return false;
    }
    return PyColor::to_color(obj, out_color);
}

// An optional color argument: omitted or None keeps `out` (the caller's default).
static bool ParseOptionalColorArg(PyObject* obj, mcrf::Color& out) {
    if (!obj || obj == Py_None) return true;
    return PyColor::to_color(obj, out);  // #450 (was a silent uint8 wrap)
}

// Interpolate between two colors
static mcrf::Color LerpColor(const mcrf::Color& a, const mcrf::Color& b, float t) {
    t = std::max(0.0f, std::min(1.0f, t));  // Clamp t to [0, 1]
    return mcrf::Color(
        static_cast<std::uint8_t>(a.r + (b.r - a.r) * t),
        static_cast<std::uint8_t>(a.g + (b.g - a.g) * t),
        static_cast<std::uint8_t>(a.b + (b.b - a.b) * t),
        static_cast<std::uint8_t>(a.a + (b.a - a.a) * t)
    );
}

// =============================================================================
// GridLayer base class
// =============================================================================

GridLayer::GridLayer(GridLayerType type, int z_index, int grid_x, int grid_y, GridData* parent)
    : type(type), z_index(z_index), grid_x(grid_x), grid_y(grid_y),
      parent_grid(parent), visible(true),
      chunks_x(0), chunks_y(0),
      cached_cell_width(0), cached_cell_height(0)
{
    initChunks();
}

GridLayer::~GridLayer() {
    // #430: drop this layer's wrapper-cache entry.
    if (serial_number != 0) mcrf::unregister_wrapper(serial_number);
}

void GridLayer::syncIdentityPin(bool pin)
{
    identity_pin.sync(pin && parent_grid != nullptr, serial_number);
}

void GridLayer::initChunks() {
    // Calculate chunk dimensions
    chunks_x = (grid_x + CHUNK_SIZE - 1) / CHUNK_SIZE;
    chunks_y = (grid_y + CHUNK_SIZE - 1) / CHUNK_SIZE;
    int total_chunks = chunks_x * chunks_y;

    // Initialize per-chunk tracking
    chunk_dirty.assign(total_chunks, true);  // All chunks start dirty
    chunk_texture_initialized.assign(total_chunks, false);
    chunk_texture_failed_size.assign(total_chunks, {0u, 0u});
    // #451: each chunk's texture is created when the chunk is first drawn
    // (ensureChunkTexture), so a layer that is never drawn needs no display.
    chunk_textures.clear();
    chunk_textures.resize(total_chunks);
}

void GridLayer::markDirty() {
    // Mark ALL chunks as dirty
    std::fill(chunk_dirty.begin(), chunk_dirty.end(), true);
    notifyGrid();
}

void GridLayer::markDirty(int x1, int y1, int x2, int y2) {
    if (x2 <= x1 || y2 <= y1) return;
    for (int cy = y1 / CHUNK_SIZE; cy <= (y2 - 1) / CHUNK_SIZE; ++cy) {
        for (int cx = x1 / CHUNK_SIZE; cx <= (x2 - 1) / CHUNK_SIZE; ++cx) {
            int idx = cy * chunks_x + cx;
            if (idx >= 0 && idx < static_cast<int>(chunk_dirty.size())) {
                chunk_dirty[idx] = true;
            }
        }
    }
    notifyGrid();
}

// #376/#427: a new z_index changes the draw order, which only sortLayers() applies,
// and only when layers_need_sort is set; markDirty() then repaints the views.
void GridLayer::setZIndex(int z) {
    z_index = z;
    if (parent_grid) parent_grid->layers_need_sort = true;
    markDirty();
}

void GridLayer::notifyGrid() {
    if (parent_grid) parent_grid->markDirty();
}

void GridLayer::markDirty(int cell_x, int cell_y) {
    // Mark only the specific chunk containing this cell
    if (cell_x < 0 || cell_x >= grid_x || cell_y < 0 || cell_y >= grid_y) return;

    int chunk_idx = getChunkIndex(cell_x, cell_y);
    if (chunk_idx >= 0 && chunk_idx < static_cast<int>(chunk_dirty.size())) {
        chunk_dirty[chunk_idx] = true;
    }
    notifyGrid();
}

int GridLayer::getChunkIndex(int cell_x, int cell_y) const {
    int cx = cell_x / CHUNK_SIZE;
    int cy = cell_y / CHUNK_SIZE;
    return cy * chunks_x + cx;
}

void GridLayer::getChunkBounds(int chunk_x, int chunk_y, int& start_x, int& start_y, int& end_x, int& end_y) const {
    start_x = chunk_x * CHUNK_SIZE;
    start_y = chunk_y * CHUNK_SIZE;
    end_x = std::min(start_x + CHUNK_SIZE, grid_x);
    end_y = std::min(start_y + CHUNK_SIZE, grid_y);
}

// #539: the vertices of the chunk being repainted. One buffer for every layer: a chunk
// is built and drawn before the next one starts. Painting runs on whichever thread
// renders: the main thread each frame, but also the calling thread of automation.screenshot()
// (which repaints dirty chunks). Nothing here enforces the thread. A screenshot from another
// thread is safe only while holding mcrfpy.lock() (the main thread is then parked between
// frames); without it, it races this buffer exactly as it already raced the GL context and
// the chunk state. Its capacity tops out at one full chunk (CHUNK_SIZE^2 cells x 6 vertices).
static std::vector<mcrf::render::Vertex>& chunkVertexScratch() {
    static std::vector<mcrf::render::Vertex> verts;
    return verts;
}

void GridLayer::syncDrawnCellSize(int cell_width, int cell_height) {
    const mcrf::Vector2i now(cell_width, cell_height);
    if (drawn_cell_size != now) {
        std::fill(chunk_dirty.begin(), chunk_dirty.end(), true);
        drawn_cell_size = now;
    }
}

void GridLayer::ensureChunkTexture(int chunk_idx, int cell_width, int cell_height) {
    if (chunk_idx < 0 || chunk_idx >= static_cast<int>(chunk_textures.size())) return;

    // Calculate chunk dimensions in cells
    int cx = chunk_idx % chunks_x;
    int cy = chunk_idx / chunks_x;
    int start_x, start_y, end_x, end_y;
    getChunkBounds(cx, cy, start_x, start_y, end_x, end_y);

    int chunk_width_cells = end_x - start_x;
    int chunk_height_cells = end_y - start_y;

    unsigned int required_width = chunk_width_cells * cell_width;
    unsigned int required_height = chunk_height_cells * cell_height;

    // Check if texture needs (re)creation
    if (chunk_texture_initialized[chunk_idx] &&
        chunk_textures[chunk_idx].size().x == required_width &&
        chunk_textures[chunk_idx].size().y == required_height &&
        cached_cell_width == cell_width &&
        cached_cell_height == cell_height) {
        return;  // Already properly sized
    }

    // #470: this size already failed; the caller keeps drawing the chunk cell by cell.
    // Don't retry (each attempt warns) until the required size changes.
    if (chunk_texture_failed_size[chunk_idx] ==
        std::make_pair(required_width, required_height)) {
        chunk_texture_initialized[chunk_idx] = false;
        return;
    }

    // Create the texture for this chunk
    try {
        chunk_textures[chunk_idx] = mcrf::render::Target::create(mcrf::Vector2u(required_width, required_height));
    } catch (const mcrf::render::DeviceError&) {
        chunk_textures[chunk_idx].reset();
    }
    if (!chunk_textures[chunk_idx]) {
        chunk_texture_initialized[chunk_idx] = false;
        chunk_texture_failed_size[chunk_idx] = {required_width, required_height};
        // Report once per chunk and size, not once per frame.
        std::ostringstream msg;
        msg << (type == GridLayerType::Color ? "ColorLayer"
                : dynamic_cast<TerminalLayer*>(this) ? "TerminalLayer" : "TileLayer")
            << " '" << name << "' (z_index " << z_index << "): could not create the "
            << required_width << "x" << required_height << " RenderTexture for chunk ("
            << cx << ", " << cy << "); drawing it cell by cell, which is much slower. "
            << "Use a smaller cell size or grid.";
        if (PyErr_WarnEx(McRFPy_API::texture_warning, msg.str().c_str(), 1) < 0) {
            mcrf::print_callback_exception();  // a user warnings hook/filter may raise anything
        }
        return;
    }
    chunk_texture_failed_size[chunk_idx] = {0u, 0u};

    chunk_texture_initialized[chunk_idx] = true;
    chunk_dirty[chunk_idx] = true;  // Force re-render after resize
    cached_cell_width = cell_width;
    cached_cell_height = cell_height;
}

void GridLayer::paintChunk(mcrf::render::RenderContext& ctx, int chunk_idx,
                           const std::vector<mcrf::render::Vertex>& verts, mcrf::render::TextureHandle texture) {
    const mcrf::render::Target& target = chunk_textures[chunk_idx];
    auto pass = ctx.beginPass(target, mcrf::Color::Transparent, mcrf::render::View::pixels(target.size()));
    if (verts.empty()) return;
    mcrf::render::Pipeline paint;
    paint.blend = mcrf::render::Blend::CachePaint;
    ctx.draw(verts, texture, paint);
}

// #701: the layer's offset. Only where the chunks are composited changes, so the cached chunk
// textures stay valid: the grid recomposites (markCompositeDirty reaches its views and their
// cache_subtree ancestors) and no chunk is marked dirty.
void GridLayer::setOffset(const mcrf::Vector2f& value) {
    if (value == offset) return;
    offset = value;
    if (parent_grid) parent_grid->markCompositeDirty();
}

bool GridLayer::getProperty(const std::string& name, mcrf::Vector2f& value) const {
    if (name != "offset") return false;
    value = offset;
    return true;
}

bool GridLayer::setProperty(const std::string& name, const mcrf::Vector2f& value) {
    if (name != "offset") return false;
    // An easing that overshoots stays finite between finite ends; a non-finite value is never
    // stored (checkVec2Target refused it as an end).
    if (!std::isfinite(value.x) || !std::isfinite(value.y)) return false;
    setOffset(value);
    return true;
}

bool GridLayer::checkVec2Target(const std::string& name, const mcrf::Vector2f& final_value) const {
    if (name == "offset" && (!std::isfinite(final_value.x) || !std::isfinite(final_value.y))) {
        PyErr_SetString(PyExc_ValueError, "offset must be finite (the animation's end is not)");
        return false;
    }
    return true;
}

// #701: a cell limit as an int. The view and the offset are finite, but their difference may
// be far outside int range (a large offset): saturate, so the range is empty, never UB.
static int floorCell(double v) {
    constexpr double lim = static_cast<double>(INT_MAX / 2);
    const double f = std::floor(v);
    return static_cast<int>(f > lim ? lim : (f < -lim ? -lim : f));
}

bool GridLayer::visibleChunks(const ViewCells& view, ChunkRange& out) const {
    // The view in the layer's own cells. Fractional edges floor: a cell is in view when any
    // part of it is (the exclusive right/bottom limits carry the view's 2-cell margin).
    const int x0 = floorCell(view.left - offset.x);
    const int y0 = floorCell(view.top - offset.y);
    const int x_limit = std::min(grid_x, floorCell(view.right - offset.x));
    const int y_limit = std::min(grid_y, floorCell(view.bottom - offset.y));
    // #536: x_limit / y_limit are exclusive cell limits, so the last visible chunk holds
    // cell (limit - 1). An empty range (limit <= 0) draws nothing.
    if (x_limit <= 0 || y_limit <= 0 || x0 >= grid_x || y0 >= grid_y) return false;
    out.left = std::max(0, x0) / CHUNK_SIZE;
    out.top = std::max(0, y0) / CHUNK_SIZE;
    out.right = std::min(chunks_x - 1, (x_limit - 1) / CHUNK_SIZE);
    out.bottom = std::min(chunks_y - 1, (y_limit - 1) / CHUNK_SIZE);
    return out.left <= out.right && out.top <= out.bottom;
}

void GridLayer::drawChunk(mcrf::render::RenderContext& ctx, int chunk_idx, float dest_x, float dest_y, float zoom) {
    const mcrf::render::Target& target = chunk_textures[chunk_idx];
    mcrf::render::Sprite chunk_sprite;   // the whole chunk texture
    chunk_sprite.setTextureRect(mcrf::IntRect(0, 0, static_cast<int>(target.size().x), static_cast<int>(target.size().y)));
    chunk_sprite.setPosition(mcrf::Vector2f(dest_x, dest_y));
    chunk_sprite.setScale(mcrf::Vector2f(zoom, zoom));
    mcrf::render::Pipeline p;
    p.blend = mcrf::render::Blend::Premultiplied;
    chunk_sprite.draw(ctx, target.handle(), p);
}

// =============================================================================
// ColorLayer implementation
// =============================================================================

ColorLayer::ColorLayer(int z_index, int grid_x, int grid_y, GridData* parent)
    : GridLayer(GridLayerType::Color, z_index, grid_x, grid_y, parent),
      colors(grid_x * grid_y, mcrf::Color::Transparent),
      perspective_visible(255, 255, 200, 64),
      perspective_discovered(100, 100, 100, 128),
      perspective_unknown(0, 0, 0, 255),
      has_perspective(false)
{}

mcrf::Color& ColorLayer::at(int x, int y) {
    return colors[y * grid_x + x];
}

const mcrf::Color& ColorLayer::at(int x, int y) const {
    return colors[y * grid_x + x];
}

void ColorLayer::fill(const mcrf::Color& color) {
    std::fill(colors.begin(), colors.end(), color);
    markDirty();  // Mark ALL chunks for re-render
}

void ColorLayer::fillRect(int x, int y, int width, int height, const mcrf::Color& color) {
    // Clamp to valid bounds
    int x1 = std::max(0, x);
    int y1 = std::max(0, y);
    // The far edge is computed in 64-bit and clamped on BOTH sides before narrowing: x + width
    // overflows int (above INT_MAX or below INT_MIN) for extreme arguments. A zero or negative
    // size ends up with x2 <= x1: nothing is written and markDirty() returns early.
    int x2 = static_cast<int>(std::clamp<long long>(static_cast<long long>(x) + width, 0, grid_x));
    int y2 = static_cast<int>(std::clamp<long long>(static_cast<long long>(y) + height, 0, grid_y));

    // Fill the rectangle
    for (int fy = y1; fy < y2; ++fy) {
        for (int fx = x1; fx < x2; ++fx) {
            colors[fy * grid_x + fx] = color;
        }
    }

    markDirty(x1, y1, x2, y2);
}

void ColorLayer::drawFOV(int source_x, int source_y, int radius,
                         TCOD_fov_algorithm_t algorithm,
                         const mcrf::Color& visible_color,
                         const mcrf::Color& discovered_color,
                         const mcrf::Color& unknown_color) {
    // Need parent grid for TCOD map access
    if (!parent_grid) {
        return;  // Cannot compute FOV without parent grid
    }

    // Import UIGrid here to avoid circular dependency in header
    // parent_grid is already a UIGrid*, we can use its tcod_map directly
    // But we need to forward declare access to it...

    // Compute FOV on the parent grid
    parent_grid->computeFOV(source_x, source_y, radius, true, algorithm);

    // Paint cells based on visibility
    for (int cy = 0; cy < grid_y; ++cy) {
        for (int cx = 0; cx < grid_x; ++cx) {
            // Check if in FOV (visible right now)
            if (parent_grid->isInFOV(cx, cy)) {
                colors[cy * grid_x + cx] = visible_color;
            }
            // Check if previously discovered (current color != unknown)
            else if (colors[cy * grid_x + cx] != unknown_color) {
                colors[cy * grid_x + cx] = discovered_color;
            }
            // Otherwise leave as unknown (or set to unknown if first time)
            else {
                colors[cy * grid_x + cx] = unknown_color;
            }
        }
    }

    // Mark entire layer dirty
    markDirty();
}

void ColorLayer::applyPerspective(std::shared_ptr<UIEntity> entity,
                                   const mcrf::Color& visible,
                                   const mcrf::Color& discovered,
                                   const mcrf::Color& unknown) {
    perspective_entity = entity;
    perspective_visible = visible;
    perspective_discovered = discovered;
    perspective_unknown = unknown;
    has_perspective = true;

    // Initial draw based on entity's current position
    updatePerspective();
}

void ColorLayer::updatePerspective() {
    if (!has_perspective) return;

    auto entity = perspective_entity.lock();
    if (!entity) {
        // Entity was deleted, clear perspective
        has_perspective = false;
        return;
    }

    if (!parent_grid) return;

    // Get entity cell position and grid's FOV settings (#295)
    int source_x = entity->cell_position.x;
    int source_y = entity->cell_position.y;
    int radius = parent_grid->fov_radius;
    TCOD_fov_algorithm_t algorithm = parent_grid->fov_algorithm;

    // Use drawFOV with our stored colors
    drawFOV(source_x, source_y, radius, algorithm,
            perspective_visible, perspective_discovered, perspective_unknown);
}

void ColorLayer::clearPerspective() {
    perspective_entity.reset();
    has_perspective = false;
}

void ColorLayer::resize(int new_grid_x, int new_grid_y) {
    std::vector<mcrf::Color> new_colors(new_grid_x * new_grid_y, mcrf::Color::Transparent);

    // Copy existing data
    int copy_x = std::min(grid_x, new_grid_x);
    int copy_y = std::min(grid_y, new_grid_y);
    for (int y = 0; y < copy_y; ++y) {
        for (int x = 0; x < copy_x; ++x) {
            new_colors[y * new_grid_x + x] = colors[y * grid_x + x];
        }
    }

    colors = std::move(new_colors);
    grid_x = new_grid_x;
    grid_y = new_grid_y;

    // Reinitialize chunks for new dimensions
    initChunks();
}

// Render a single chunk to its cached texture
void ColorLayer::renderChunkToTexture(mcrf::render::RenderContext& ctx, int chunk_x, int chunk_y,
                                      int cell_width, int cell_height) {
    int chunk_idx = chunk_y * chunks_x + chunk_x;
    if (chunk_idx < 0 || chunk_idx >= static_cast<int>(chunk_textures.size())) return;

    ensureChunkTexture(chunk_idx, cell_width, cell_height);
    if (!chunk_texture_initialized[chunk_idx]) return;

    // Get chunk bounds
    int start_x, start_y, end_x, end_y;
    getChunkBounds(chunk_x, chunk_y, start_x, start_y, end_x, end_y);

    // #539: one vertex array for the whole chunk (two triangles per non-transparent cell,
    // positions relative to the chunk origin), drawn once.
    std::vector<mcrf::render::Vertex>& verts = chunkVertexScratch();
    verts.clear();
    const float cw = static_cast<float>(cell_width), ch = static_cast<float>(cell_height);
    for (int x = start_x; x < end_x; ++x) {
        const float px = (x - start_x) * cw;
        for (int y = start_y; y < end_y; ++y) {
            const mcrf::Color& color = at(x, y);
            if (color.a == 0) continue;  // Skip fully transparent
            const float py = (y - start_y) * ch;
            verts.emplace_back(mcrf::Vector2f(px, py), color);
            verts.emplace_back(mcrf::Vector2f(px, py + ch), color);
            verts.emplace_back(mcrf::Vector2f(px + cw, py), color);
            verts.emplace_back(mcrf::Vector2f(px + cw, py), color);
            verts.emplace_back(mcrf::Vector2f(px, py + ch), color);
            verts.emplace_back(mcrf::Vector2f(px + cw, py + ch), color);
        }
    }
    paintChunk(ctx, chunk_idx, verts, {});
    chunk_dirty[chunk_idx] = false;
    if (Resources::game) ++Resources::game->metrics.gridChunksRepainted;
}

void ColorLayer::render(mcrf::render::RenderContext& ctx,
                       float left_spritepixels, float top_spritepixels,
                       const ViewCells& view,
                       float zoom, int cell_width, int cell_height) {
    if (!visible) return;
    syncDrawnCellSize(cell_width, cell_height);  // #454: another view may draw other cell sizes

    // Calculate visible chunk range (#701: in the layer's cells, moved by its offset)
    ChunkRange range;
    if (!visibleChunks(view, range)) return;
    const int chunk_left = range.left, chunk_top = range.top;
    const int chunk_right = range.right, chunk_bottom = range.bottom;
    // #701: the offset moves the layer's cells within the grid's pixels; every position below
    // is (cell * cell_size - left_spritepixels) * zoom, so moving the camera origin moves them all.
    left_spritepixels -= offset.x * cell_width;
    top_spritepixels -= offset.y * cell_height;

    // Iterate only over visible chunks
    for (int cy = chunk_top; cy <= chunk_bottom; ++cy) {
        for (int cx = chunk_left; cx <= chunk_right; ++cx) {
            int chunk_idx = cy * chunks_x + cx;

            // Re-render chunk only if dirty AND visible
            if (chunk_dirty[chunk_idx] || !chunk_texture_initialized[chunk_idx]) {
                renderChunkToTexture(ctx, cx, cy, cell_width, cell_height);
            }

            if (!chunk_texture_initialized[chunk_idx]) {
                // Fallback: direct rendering for this chunk
                int start_x, start_y, end_x, end_y;
                getChunkBounds(cx, cy, start_x, start_y, end_x, end_y);

                mcrf::render::RectShape rect(mcrf::Vector2f(cell_width * zoom, cell_height * zoom));   // #755 S3

                for (int x = start_x; x < end_x; ++x) {
                    for (int y = start_y; y < end_y; ++y) {
                        const mcrf::Color& color = at(x, y);
                        if (color.a == 0) continue;

                        auto pixel_pos = mcrf::Vector2f(
                            (x * cell_width - left_spritepixels) * zoom,
                            (y * cell_height - top_spritepixels) * zoom
                        );
                        rect.setPosition(pixel_pos);
                        rect.setFillColor(color);
                        rect.draw(ctx);
                    }
                }
                continue;
            }

            // Blit this chunk's texture to target
            int start_x, start_y, end_x, end_y;
            getChunkBounds(cx, cy, start_x, start_y, end_x, end_y);

            // Chunk position in world pixel coordinates
            float chunk_world_x = start_x * cell_width;
            float chunk_world_y = start_y * cell_height;

            // Position in target (accounting for viewport offset and zoom)
            float dest_x = (chunk_world_x - left_spritepixels) * zoom;
            float dest_y = (chunk_world_y - top_spritepixels) * zoom;

            drawChunk(ctx, chunk_idx, dest_x, dest_y, zoom);
        }
    }
}

// =============================================================================
// TileLayer implementation
// =============================================================================

TileLayer::TileLayer(int z_index, int grid_x, int grid_y, GridData* parent,
                     std::shared_ptr<PyTexture> texture)
    : GridLayer(GridLayerType::Tile, z_index, grid_x, grid_y, parent),
      tiles(grid_x * grid_y, -1),  // -1 = no tile
      texture(texture)
{}

int& TileLayer::at(int x, int y) {
    return tiles[y * grid_x + x];
}

int TileLayer::at(int x, int y) const {
    return tiles[y * grid_x + x];
}

void TileLayer::fill(int tile_index) {
    std::fill(tiles.begin(), tiles.end(), tile_index);
    markDirty();  // Mark ALL chunks for re-render
}

void TileLayer::fillRect(int x, int y, int width, int height, int tile_index) {
    // Clamp to valid bounds
    int x1 = std::max(0, x);
    int y1 = std::max(0, y);
    // The far edge is computed in 64-bit and clamped on BOTH sides before narrowing: x + width
    // overflows int (above INT_MAX or below INT_MIN) for extreme arguments. A zero or negative
    // size ends up with x2 <= x1: nothing is written and markDirty() returns early.
    int x2 = static_cast<int>(std::clamp<long long>(static_cast<long long>(x) + width, 0, grid_x));
    int y2 = static_cast<int>(std::clamp<long long>(static_cast<long long>(y) + height, 0, grid_y));

    // Fill the rectangle
    for (int fy = y1; fy < y2; ++fy) {
        for (int fx = x1; fx < x2; ++fx) {
            tiles[fy * grid_x + fx] = tile_index;
        }
    }

    markDirty(x1, y1, x2, y2);
}

void TileLayer::resize(int new_grid_x, int new_grid_y) {
    std::vector<int> new_tiles(new_grid_x * new_grid_y, -1);

    // Copy existing data
    int copy_x = std::min(grid_x, new_grid_x);
    int copy_y = std::min(grid_y, new_grid_y);
    for (int y = 0; y < copy_y; ++y) {
        for (int x = 0; x < copy_x; ++x) {
            new_tiles[y * new_grid_x + x] = tiles[y * grid_x + x];
        }
    }

    tiles = std::move(new_tiles);
    grid_x = new_grid_x;
    grid_y = new_grid_y;

    // Reinitialize chunks for new dimensions
    initChunks();
}

std::shared_ptr<PyTexture> TileLayer::drawTexture() const {
    if (texture) return texture;
    if (!parent_grid) return nullptr;
    // #454: while a view draws, its view_texture (else the data's); otherwise the data's.
    return parent_grid->drawing_texture ? parent_grid->drawing_texture : parent_grid->getTexture();
}

// Render a single chunk to its cached texture
void TileLayer::renderChunkToTexture(mcrf::render::RenderContext& ctx, int chunk_x, int chunk_y,
                                     int cell_width, int cell_height) {
    auto texture = drawTexture();
    if (!texture) return;

    int chunk_idx = chunk_y * chunks_x + chunk_x;
    if (chunk_idx < 0 || chunk_idx >= static_cast<int>(chunk_textures.size())) return;

    ensureChunkTexture(chunk_idx, cell_width, cell_height);
    if (!chunk_texture_initialized[chunk_idx]) return;

    // Get chunk bounds
    int start_x, start_y, end_x, end_y;
    getChunkBounds(chunk_x, chunk_y, start_x, start_y, end_x, end_y);

    // #539: one vertex array for the whole chunk, drawn once with the layer's texture.
    // Each quad is what PyTexture::sprite() built: the sprite's display rectangle
    // (#235), scaled by cellFit (#480: a tile fills exactly its cell, whatever the
    // texture's sprite size), with its top-left at the cell's top-left.
    const mcrf::Vector2f fit = texture->cellFit(cell_width, cell_height);
    const int sprite_count = texture->getSpriteCount();
    const int sheet_w = texture->getSheetWidth();
    const float dw = static_cast<float>(texture->getDisplayWidth());
    const float dh = static_cast<float>(texture->getDisplayHeight());
    const float qw = dw * fit.x, qh = dh * fit.y;

    std::vector<mcrf::render::Vertex>& verts = chunkVertexScratch();
    verts.clear();
    // Same cell order as the per-sprite loop this replaces, so that sprites whose display
    // rectangle is larger than the cell overlap their neighbours the same way.
    for (int x = start_x; x < end_x; ++x) {
        const float px = static_cast<float>((x - start_x) * cell_width);
        for (int y = start_y; y < end_y; ++y) {
            int tile_index = at(x, y);
            // -1 is "no tile"; anything outside the texture's cells is not rendered either
            // (#524): the layer stores any int.
            if (tile_index < 0 || tile_index >= sprite_count) continue;

            const float py = static_cast<float>((y - start_y) * cell_height);
            const float u = static_cast<float>((tile_index % sheet_w) * texture->sprite_width
                                               + texture->display_offset_x);
            const float v = static_cast<float>((tile_index / sheet_w) * texture->sprite_height
                                               + texture->display_offset_y);
            const mcrf::Color white = mcrf::Color::White;
            verts.emplace_back(mcrf::Vector2f(px, py), white, mcrf::Vector2f(u, v));
            verts.emplace_back(mcrf::Vector2f(px, py + qh), white, mcrf::Vector2f(u, v + dh));
            verts.emplace_back(mcrf::Vector2f(px + qw, py), white, mcrf::Vector2f(u + dw, v));
            verts.emplace_back(mcrf::Vector2f(px + qw, py), white, mcrf::Vector2f(u + dw, v));
            verts.emplace_back(mcrf::Vector2f(px, py + qh), white, mcrf::Vector2f(u, v + dh));
            verts.emplace_back(mcrf::Vector2f(px + qw, py + qh), white, mcrf::Vector2f(u + dw, v + dh));
        }
    }
    paintChunk(ctx, chunk_idx, verts, verts.empty() ? mcrf::render::TextureHandle{} : texture->handle());
    chunk_dirty[chunk_idx] = false;
    if (Resources::game) ++Resources::game->metrics.gridChunksRepainted;
}

void TileLayer::render(mcrf::render::RenderContext& ctx,
                      float left_spritepixels, float top_spritepixels,
                      const ViewCells& view,
                      float zoom, int cell_width, int cell_height) {
    auto texture = drawTexture();
    if (!visible || !texture) return;
    syncDrawnCellSize(cell_width, cell_height);  // #454: another view may draw other cell sizes
    // #454: the cached chunks show the texture they were drawn with. (Not markDirty():
    // nothing else needs repainting, and this is the middle of a paint.)
    if (drawn_with.lock() != texture) {
        std::fill(chunk_dirty.begin(), chunk_dirty.end(), true);
        drawn_with = texture;
    }

    // Calculate visible chunk range (#701: in the layer's cells, moved by its offset)
    ChunkRange range;
    if (!visibleChunks(view, range)) return;
    const int chunk_left = range.left, chunk_top = range.top;
    const int chunk_right = range.right, chunk_bottom = range.bottom;
    // #701: the offset moves the layer's cells within the grid's pixels; every position below
    // is (cell * cell_size - left_spritepixels) * zoom, so moving the camera origin moves them all.
    left_spritepixels -= offset.x * cell_width;
    top_spritepixels -= offset.y * cell_height;

    // Iterate only over visible chunks
    for (int cy = chunk_top; cy <= chunk_bottom; ++cy) {
        for (int cx = chunk_left; cx <= chunk_right; ++cx) {
            int chunk_idx = cy * chunks_x + cx;

            // Re-render chunk only if dirty AND visible
            if (chunk_dirty[chunk_idx] || !chunk_texture_initialized[chunk_idx]) {
                renderChunkToTexture(ctx, cx, cy, cell_width, cell_height);
            }

            if (!chunk_texture_initialized[chunk_idx]) {
                // Fallback: direct rendering for this chunk (#480: same cell fit as the chunk)
                const mcrf::Vector2f fit = texture->cellFit(cell_width, cell_height);
                const int sprite_count = texture->getSpriteCount();
                int start_x, start_y, end_x, end_y;
                getChunkBounds(cx, cy, start_x, start_y, end_x, end_y);

                for (int x = start_x; x < end_x; ++x) {
                    for (int y = start_y; y < end_y; ++y) {
                        int tile_index = at(x, y);
                        if (tile_index < 0 || tile_index >= sprite_count) continue;  // #524

                        auto pixel_pos = mcrf::Vector2f(
                            (x * cell_width - left_spritepixels) * zoom,
                            (y * cell_height - top_spritepixels) * zoom
                        );
                        texture->sprite(tile_index, pixel_pos, fit * zoom).draw(ctx, texture->handle());
                    }
                }
                continue;
            }

            // Blit this chunk's texture to target
            int start_x, start_y, end_x, end_y;
            getChunkBounds(cx, cy, start_x, start_y, end_x, end_y);

            // Chunk position in world pixel coordinates
            float chunk_world_x = start_x * cell_width;
            float chunk_world_y = start_y * cell_height;

            // Position in target (accounting for viewport offset and zoom)
            float dest_x = (chunk_world_x - left_spritepixels) * zoom;
            float dest_y = (chunk_world_y - top_spritepixels) * zoom;

            drawChunk(ctx, chunk_idx, dest_x, dest_y, zoom);
        }
    }
}

// =============================================================================
// Python API - ColorLayer
// =============================================================================

// ============================================================================
// #335 - layer.edit() zero-copy buffer context manager
//   with layer.edit() as view:   # ColorLayer -> (h,w,4) uint8; TileLayer -> (h,w) int32
//       view[...] = ...          # writes alias the layer's data (no copy)
//   # on __exit__ the whole layer is conservatively invalidated (markDirty),
//   # so the edit re-renders. Writable views are ONLY reachable via edit() (#328).
// ============================================================================
int PyGridLayerAPI::LayerEdit_getbuffer(PyObject* exporter, Py_buffer* view, int flags) {
    PyLayerEditObject* self = (PyLayerEditObject*)exporter;
    GridLayer* L = self->layer.get();
    if (!L) {
        PyErr_SetString(PyExc_RuntimeError, "layer edit view is no longer valid");
        view->obj = nullptr;
        return -1;
    }
    // #550: a TerminalLayer's cells belong to its emulator; its view is read-only.
    const bool read_only = dynamic_cast<TerminalLayer*>(L) != nullptr;
    if (read_only && (flags & PyBUF_WRITABLE)) {
        PyErr_SetString(PyExc_BufferError,
                        "TerminalLayer.edit() is read-only: the terminal owns the cells "
                        "(write through write(), print() or set())");
        view->obj = nullptr;
        return -1;
    }
    L->prepareRead();
    const Py_ssize_t w = L->grid_x;
    const Py_ssize_t h = L->grid_y;
    if (L->type == GridLayerType::Color) {
        ColorLayer* cl = static_cast<ColorLayer*>(L);
        view->buf = cl->colors.data();                 // mcrf::Color == 4 contiguous uint8 (r,g,b,a)
        view->len = w * h * 4;
        view->itemsize = 1;
        view->format = (flags & PyBUF_FORMAT) ? const_cast<char*>("B") : nullptr;
        view->ndim = 3;
        self->shape[0] = h; self->shape[1] = w; self->shape[2] = 4;
        self->strides[0] = w * 4; self->strides[1] = 4; self->strides[2] = 1;
    } else {
        TileLayer* tl = static_cast<TileLayer*>(L);
        view->buf = tl->tiles.data();
        view->len = w * h * (Py_ssize_t)sizeof(int);
        view->itemsize = sizeof(int);
        view->format = (flags & PyBUF_FORMAT) ? const_cast<char*>("i") : nullptr;  // int32
        view->ndim = 2;
        self->shape[0] = h; self->shape[1] = w;
        self->strides[0] = w * (Py_ssize_t)sizeof(int); self->strides[1] = sizeof(int);
    }
    view->obj = exporter;
    Py_INCREF(exporter);
    view->readonly = read_only ? 1 : 0;
    view->shape = self->shape;
    view->strides = (flags & PyBUF_STRIDES) ? self->strides : nullptr;
    view->suboffsets = nullptr;
    view->internal = nullptr;
    return 0;
}

PyObject* PyGridLayerAPI::LayerEdit_enter(PyObject* self, PyObject* Py_UNUSED(args)) {
    PyLayerEditObject* e = (PyLayerEditObject*)self;
    if (!e->layer) {
        PyErr_SetString(PyExc_RuntimeError, "layer edit view is no longer valid");
        return nullptr;
    }
    e->active = true;
    return PyMemoryView_FromObject(self);  // memoryview holds a ref to self (the exporter)
}

PyObject* PyGridLayerAPI::LayerEdit_exit(PyObject* self, PyObject* args) {
    (void)args;
    PyLayerEditObject* e = (PyLayerEditObject*)self;
    if (e->active && e->layer && !dynamic_cast<TerminalLayer*>(e->layer.get())) {  // #550: read-only, nothing changed
        e->layer->markDirty();  // #328 conservative whole-layer invalidation (bumps content_generation, #351)
    }
    e->active = false;
    Py_RETURN_FALSE;  // do not suppress exceptions raised inside the with-block
}

void PyGridLayerAPI::LayerEdit_dealloc(PyObject* self) {
    PyLayerEditObject* e = (PyLayerEditObject*)self;
    Py_XDECREF(e->layer_pyobj);
    e->layer.reset();
    Py_TYPE(self)->tp_free(self);
}

PyMethodDef PyGridLayerAPI::LayerEdit_methods[] = {
    {"__enter__", (PyCFunction)PyGridLayerAPI::LayerEdit_enter, METH_NOARGS,
     MCRF_METHOD(_LayerEdit, __enter__,
         MCRF_SIG("()", "memoryview"),
         MCRF_DESC("Enter the edit context; returns a writable zero-copy view of the layer data.")
     )},
    {"__exit__", (PyCFunction)PyGridLayerAPI::LayerEdit_exit, METH_VARARGS,
     MCRF_METHOD(_LayerEdit, __exit__,
         MCRF_SIG("(exc_type, exc_value, traceback)", "bool"),
         MCRF_DESC("Exit the edit context; conservatively invalidates the whole layer so the edit re-renders.")
     )},
    {NULL}
};

PyBufferProcs PyGridLayerAPI::LayerEdit_as_buffer = {
    .bf_getbuffer = PyGridLayerAPI::LayerEdit_getbuffer,
    .bf_releasebuffer = nullptr,
};

static PyObject* makeLayerEdit(std::shared_ptr<GridLayer> layer, PyObject* layer_pyobj) {
    auto* e = (PyLayerEditObject*)mcrfpydef::PyLayerEditType.tp_alloc(&mcrfpydef::PyLayerEditType, 0);
    if (!e) return nullptr;
    e->layer = layer;                 // tp_alloc zero-inits -> valid empty shared_ptr to assign into
    e->layer_pyobj = layer_pyobj;
    Py_XINCREF(layer_pyobj);
    e->active = false;
    return (PyObject*)e;
}

PyObject* PyGridLayerAPI::ColorLayer_edit(PyColorLayerObject* self, PyObject* Py_UNUSED(args)) {
    if (!self->data) { PyErr_SetString(PyExc_RuntimeError, "ColorLayer not initialized"); return nullptr; }
    return makeLayerEdit(self->data, (PyObject*)self);
}

PyObject* PyGridLayerAPI::TileLayer_edit(PyTileLayerObject* self, PyObject* Py_UNUSED(args)) {
    if (!self->data) { PyErr_SetString(PyExc_RuntimeError, "TileLayer not initialized"); return nullptr; }
    return makeLayerEdit(self->data, (PyObject*)self);
}

// =============================================================================
// #701: offset and animate(), shared by ColorLayer and TileLayer (and so TerminalLayer)
// =============================================================================
namespace {

template <class Obj>
PyObject* layer_get_offset(Obj* self, void*) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }
    return PyVector(self->data->offset).pyObject();
}

template <class Obj>
int layer_set_offset(Obj* self, PyObject* value, void*) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return -1;
    }
    if (!value) {
        PyErr_SetString(PyExc_TypeError, "offset cannot be deleted");
        return -1;
    }
    mcrf::Vector2f v;
    if (!mcrf::to_vector2f(value, v, "offset")) return -1;   // nan / inf: ValueError
    self->data->setOffset(v);
    return 0;
}

// The type name animate()'s errors give: what the layer is (a TerminalLayer's wrapper is a
// PyTileLayerObject).
const char* layer_type_name(const GridLayer& layer) {
    if (layer.type == GridLayerType::Color) return "ColorLayer";
    return dynamic_cast<const TerminalLayer*>(&layer) ? "TerminalLayer" : "TileLayer";
}

template <class Obj>
PyObject* layer_animate(Obj* self, PyObject* args, PyObject* kwds) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }
    std::shared_ptr<GridLayer> layer = self->data;
    return mcrf::animate(layer, layer_type_name(*layer), args, kwds,
        [](Animation& a, const std::shared_ptr<GridLayer>& t) { a.startLayer(t); });
}

}  // namespace

#define MCRF_LAYER_OFFSET_TEXT \
    "Where the layer is drawn (Vector), in grid cells, fractions allowed; " \
        "default (0, 0). The layer's cell (x, y) draws at grid cell (x + offset.x, y + offset.y). " \
        "Drawing only: at(), set() and the other data methods, GridPoint data and the grid's cell " \
        "callbacks stay in their own cells. Changing it repaints no cached chunk. Animatable: " \
        "layer.animate('offset', (x, y), duration). Raises ValueError for nan or inf."

#define MCRF_LAYER_ANIMATE_BODY \
        MCRF_SIG("(property: str, target: Any, duration: float, easing=None, delta=False, loop=False, callback=None, conflict_mode='replace', hold=None)", "Animation"), \
        MCRF_DESC("Create and start an animation on this layer's property. The one animatable property is 'offset' (#701)."), \
        MCRF_ARGS_START \
        MCRF_ARG("property", "'offset'") \
        MCRF_ARG("target", "Target offset in grid cells: a Vector or (x, y)") \
        MCRF_ARG("duration", "Animation duration in seconds. 0 sets the value and runs the callback as soon as the animation starts: before animate() returns, or, queued behind another, when its turn comes") \
        MCRF_ARG("easing", "Easing function: Easing enum value, string name, or None for linear") \
        MCRF_ARG("delta", "If True, target is relative to the current offset") \
        MCRF_ARG("loop", "If True, the animation repeats from its start when it reaches the end") \
        MCRF_ARG("callback", "Optional callable(target, property, value), invoked when the animation completes") \
        MCRF_ARG("conflict_mode", "'replace' (default), 'queue', or 'error' if the property is already animating (as Frame.animate)") \
        MCRF_ARG("hold", "Pose rate: seconds each value is held, or None (default) for continuous (as Frame.animate)") \
        MCRF_RETURNS("Animation object for monitoring progress") \
        MCRF_RAISES("ValueError", "If the name is not 'offset', or the end is not finite") \
        MCRF_RAISES("TypeError", "If the target is not a Vector or (x, y)")

PyMethodDef PyGridLayerAPI::ColorLayer_methods[] = {
    {"animate", (PyCFunction)layer_animate<PyColorLayerObject>, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(ColorLayer, animate, MCRF_LAYER_ANIMATE_BODY)},
    {"edit", (PyCFunction)PyGridLayerAPI::ColorLayer_edit, METH_NOARGS,
     MCRF_METHOD(ColorLayer, edit,
         MCRF_SIG("()", "context manager"),
         MCRF_DESC("Context manager yielding a zero-copy, writable view of the layer's "
                   "RGBA data with shape (height, width, 4), dtype uint8. Writes to the "
                   "view alias the layer's storage (no copy). On exit the whole layer is "
                   "invalidated and re-rendered.")
         MCRF_NOTE("Use as `with layer.edit() as view:` -- e.g. np.asarray(view)[...] = ....")
         MCRF_LINK("docs/api-stability.md", "Bulk-edit convention (#328)")
     )},
    {"at", (PyCFunction)PyGridLayerAPI::ColorLayer_at, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(ColorLayer, at,
         MCRF_SIG("(pos: tuple | Vector) or (x: int, y: int)", "Color"),
         MCRF_DESC("Get the color at a cell position.")
         MCRF_ARGS_START
         MCRF_ARG("pos", "Cell as (x, y) tuple, list, or Vector (fractions are floored); or pass x and y separately")
         MCRF_RETURNS("Color at the specified cell")
         MCRF_RAISES("IndexError", "If coordinates are out of bounds")
     )},
    {"set", (PyCFunction)PyGridLayerAPI::ColorLayer_set, METH_VARARGS,
     MCRF_METHOD(ColorLayer, set,
         MCRF_SIG("(pos, color: Color)", "None"),
         MCRF_DESC("Set the color at a cell position.")
         MCRF_ARGS_START
         MCRF_ARG("pos", "Cell as (x, y) tuple, list, or Vector (fractions are floored)")
         MCRF_ARG("color", "Color object or (r, g, b[, a]) tuple")
         MCRF_RAISES("IndexError", "If coordinates are out of bounds")
     )},
    {"fill", (PyCFunction)PyGridLayerAPI::ColorLayer_fill, METH_VARARGS,
     MCRF_METHOD(ColorLayer, fill,
         MCRF_SIG("(color: Color)", "None"),
         MCRF_DESC("Fill the entire layer with the specified color.")
         MCRF_ARGS_START
         MCRF_ARG("color", "Color object or (r, g, b[, a]) tuple")
     )},
    {"fill_rect", (PyCFunction)PyGridLayerAPI::ColorLayer_fill_rect, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(ColorLayer, fill_rect,
         MCRF_SIG("(pos: tuple, size: tuple, color: Color)", "None"),
         MCRF_DESC("Fill a rectangular region with a color.")
         MCRF_ARGS_START
         MCRF_ARG("pos", "Top-left corner: (x, y) tuple, list or Vector")
         MCRF_ARG("size", "Dimensions: (width, height) tuple, list or Vector")
         MCRF_ARG("color", "Color object or (r, g, b[, a]) tuple")
     )},
    {"draw_fov", (PyCFunction)PyGridLayerAPI::ColorLayer_draw_fov, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(ColorLayer, draw_fov,
         MCRF_SIG("(source: tuple, radius: int | None = None, fov: FOV | None = None, visible: Color | None = None, discovered: Color | None = None, unknown: Color | None = None)", "None"),
         MCRF_DESC("Paint cells based on field-of-view visibility from a source position.")
         MCRF_ARGS_START
         MCRF_ARG("source", "FOV origin as (x, y)")
         MCRF_ARG("radius", "FOV radius; defaults to the grid's fov_radius")
         MCRF_ARG("fov", "FOV algorithm; defaults to the grid's fov setting")
         MCRF_ARG("visible", "Color for currently visible cells")
         MCRF_ARG("discovered", "Color for previously seen cells")
         MCRF_ARG("unknown", "Color for never-seen cells")
         MCRF_NOTE("Layer must be attached to a grid for FOV calculation.")
     )},
    {"apply_perspective", (PyCFunction)PyGridLayerAPI::ColorLayer_apply_perspective, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(ColorLayer, apply_perspective,
         MCRF_SIG("(entity: Entity, visible: Color | None = None, discovered: Color | None = None, unknown: Color | None = None)", "None"),
         MCRF_DESC("Bind this layer to an entity for automatic FOV updates. After binding, call update_perspective() when the entity moves.")
         MCRF_ARGS_START
         MCRF_ARG("entity", "The entity whose perspective to track")
         MCRF_ARG("visible", "Color for currently visible cells")
         MCRF_ARG("discovered", "Color for previously seen cells")
         MCRF_ARG("unknown", "Color for never-seen cells")
     )},
    {"update_perspective", (PyCFunction)PyGridLayerAPI::ColorLayer_update_perspective, METH_NOARGS,
     MCRF_METHOD(ColorLayer, update_perspective,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Redraw FOV based on the bound entity's current position. Call this after the entity moves to update the visibility layer.")
         MCRF_RAISES("RuntimeError", "If no perspective binding has been set via apply_perspective()")
     )},
    {"clear_perspective", (PyCFunction)PyGridLayerAPI::ColorLayer_clear_perspective, METH_NOARGS,
     MCRF_METHOD(ColorLayer, clear_perspective,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Remove the perspective binding from this layer.")
     )},
    {"apply_threshold", (PyCFunction)PyGridLayerAPI::ColorLayer_apply_hmap_threshold, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(ColorLayer, apply_threshold,
         MCRF_SIG("(source: HeightMap, range: tuple, color: Color)", "ColorLayer"),
         MCRF_DESC("Set a fixed color for cells where the HeightMap value falls within a range.")
         MCRF_ARGS_START
         MCRF_ARG("source", "Source heightmap (must match layer dimensions)")
         MCRF_ARG("range", "Value range as (min, max) inclusive")
         MCRF_ARG("color", "Color or (r, g, b[, a]) tuple to set for cells in range")
         MCRF_RETURNS("self for method chaining")
     )},
    {"apply_gradient", (PyCFunction)PyGridLayerAPI::ColorLayer_apply_gradient, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(ColorLayer, apply_gradient,
         MCRF_SIG("(source: HeightMap, range: tuple, color_low: Color, color_high: Color)", "ColorLayer"),
         MCRF_DESC("Interpolate between two colors based on HeightMap value within a range. Uses the original heightmap value for smooth transitions.")
         MCRF_ARGS_START
         MCRF_ARG("source", "Source heightmap (must match layer dimensions)")
         MCRF_ARG("range", "Value range as (min, max) inclusive")
         MCRF_ARG("color_low", "Color at range minimum")
         MCRF_ARG("color_high", "Color at range maximum")
         MCRF_RETURNS("self for method chaining")
     )},
    {"apply_ranges", (PyCFunction)PyGridLayerAPI::ColorLayer_apply_ranges, METH_VARARGS,
     MCRF_METHOD(ColorLayer, apply_ranges,
         MCRF_SIG("(source: HeightMap, ranges: list)", "ColorLayer"),
         MCRF_DESC("Apply multiple color assignments from a HeightMap in a single pass. Later ranges override earlier ones if overlapping.")
         MCRF_ARGS_START
         MCRF_ARG("source", "Source heightmap (must match layer dimensions)")
         MCRF_ARG("ranges", "List of range specs: ((min, max), color) for fixed or ((min, max), (color_low, color_high)) for gradient; colors may be Color objects, tuples or names")
         MCRF_RETURNS("self for method chaining")
         MCRF_NOTE("Cells not matching any range are left unchanged.")
     )},
    {NULL}
};

PyGetSetDef PyGridLayerAPI::ColorLayer_getsetters[] = {
    {"z_index", (getter)PyGridLayerAPI::ColorLayer_get_z_index,
                (setter)PyGridLayerAPI::ColorLayer_set_z_index,
     MCRF_PROPERTY(z_index, "Layer z-order (int). Negative values render below entities."), NULL},
    {"visible", (getter)PyGridLayerAPI::ColorLayer_get_visible,
                (setter)PyGridLayerAPI::ColorLayer_set_visible,
     MCRF_PROPERTY(visible, "Whether the layer is rendered (bool)."), NULL},
    {"offset", (getter)layer_get_offset<PyColorLayerObject>, (setter)layer_set_offset<PyColorLayerObject>,
     MCRF_PROPERTY(offset, MCRF_LAYER_OFFSET_TEXT), NULL},
    {"grid_size", (getter)PyGridLayerAPI::ColorLayer_get_grid_size, NULL,
     MCRF_PROPERTY(grid_size, "Layer dimensions as (width, height) tuple (tuple, read-only)."), NULL},
    {"name", (getter)PyGridLayerAPI::ColorLayer_get_name, NULL,
     MCRF_PROPERTY(name, "Layer name (str, read-only). Used for Grid.layer(name) lookup."), NULL},
    {"grid", (getter)PyGridLayerAPI::ColorLayer_get_grid,
             (setter)PyGridLayerAPI::ColorLayer_set_grid,
     MCRF_PROPERTY(grid, "Parent Grid or None (Grid | None). Setting manages layer association and handles lazy allocation."), NULL},
    {NULL}
};

// #430: one wrapper per layer, keyed on GridLayer::serial_number.
template <typename Obj, typename Layer>
static PyObject* layer_wrapper(const std::shared_ptr<GridLayer>& layer,
                               const std::shared_ptr<GridData>& grid, PyTypeObject* type)
{
    PyObject* result = mcrf::cached_wrapper<Obj>(layer->serial_number, type, [&](Obj* o) {
        new (&o->data) std::shared_ptr<Layer>(std::static_pointer_cast<Layer>(layer));
        new (&o->grid) std::weak_ptr<GridData>(grid);
    });
    if (!result) return nullptr;
    // A live wrapper is asked for by the grid that holds its layer: its grid
    // reference must name that grid.
    auto* o = (Obj*)result;
    if (o->grid.lock() != grid) o->grid = grid;
    layer->syncIdentityPin();   // #651: pin a new wrapper for a layer in a grid
    return result;
}

PyObject* PyGridLayerAPI::pyobject_for(const std::shared_ptr<GridLayer>& layer,
                                       const std::shared_ptr<GridData>& grid)
{
    if (!layer) Py_RETURN_NONE;
    switch (layer->type) {
        case GridLayerType::Color:
            return layer_wrapper<PyColorLayerObject, ColorLayer>(layer, grid, &mcrfpydef::PyColorLayerType);
        case GridLayerType::Tile:
            // #550: a TerminalLayer comes back as one (the C++ object holds its state)
            if (dynamic_cast<TerminalLayer*>(layer.get()))
                return layer_wrapper<PyTileLayerObject, TileLayer>(layer, grid, &mcrfpydef::PyTerminalLayerType);
            return layer_wrapper<PyTileLayerObject, TileLayer>(layer, grid, &mcrfpydef::PyTileLayerType);
    }
    PyErr_SetString(PyExc_SystemError, "GridLayer has an unknown layer type");
    return nullptr;
}

int PyGridLayerAPI::ColorLayer_init(PyColorLayerObject* self, PyObject* args, PyObject* kwds) {
    // 1.0 API freeze: positional order is now (name, z_index, ...).
    static const char* kwlist[] = {"name", "z_index", "grid_size", "grid", NULL};
    int z_index = -1;
    const char* name_str = nullptr;
    PyObject* grid_size_obj = nullptr;
    PyObject* grid_obj = nullptr;
    int grid_x = 0, grid_y = 0;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|ziOO", const_cast<char**>(kwlist),
                                     &name_str, &z_index, &grid_size_obj, &grid_obj)) {
        return -1;
    }

    // Validate grid kwarg type up-front (before allocating data).
    if (grid_obj && grid_obj != Py_None &&
        !PyObject_TypeCheck(grid_obj, &mcrfpydef::PyGridDataType) &&
        !PyObject_TypeCheck(grid_obj, &mcrfpydef::PyUIGridViewType)) {
        PyErr_SetString(PyExc_TypeError, "grid must be a mcrfpy.Grid instance");
        return -1;
    }

    // Parse grid_size if provided
    if (grid_size_obj && grid_size_obj != Py_None) {
        // the integer position helper: out of int range is OverflowError (the old long -> int
        // assignment wrapped 2**32 + 3 to 3), floats floor, held references (#540)
        if (!PyPosition_FromObjectInt(grid_size_obj, &grid_x, &grid_y, "grid_size")) return -1;

        // Positive, like Grid(grid_size=): a negative size used to be accepted and fill() "worked" on it
        if (grid_x < 0 || grid_y < 0) {
            PyErr_SetString(PyExc_ValueError, "ColorLayer dimensions cannot be negative (0 means size from the grid)");
            return -1;
        }

        // #212 - Validate against GRID_MAX
        if (grid_x > GRID_MAX || grid_y > GRID_MAX) {
            PyErr_Format(PyExc_ValueError,
                "ColorLayer dimensions cannot exceed %d (got %dx%d)",
                GRID_MAX, grid_x, grid_y);
            return -1;
        }
    }

    // Create the layer (will be attached to grid via add_layer or layer.grid setter)
    // #430: a re-run __init__ replaces the layer; the old one (possibly still in a
    // grid) must no longer resolve to this wrapper.
    if (self->data && self->data->serial_number != 0) {
        mcrf::unregister_wrapper(self->data->serial_number);
    }
    if (self->data) self->data->syncIdentityPin(false);   // #651: nor be pinned to it
    self->data = std::make_shared<ColorLayer>(z_index, grid_x, grid_y, nullptr);
    if (name_str) {
        self->data->name = name_str;
    }
    self->grid.reset();

    // #430: this wrapper is THE Python object for the new layer, so grid.layer(name)
    // and grid.layers return it.
    if (mcrf::register_wrapper(self->data->serial_number, (PyObject*)self) < 0) return -1;

    // Auto-attach to grid via grid.add_layer(self) if grid= was supplied.
    if (grid_obj && grid_obj != Py_None) {
        PyObject* result = PyObject_CallMethod(grid_obj, "add_layer", "O", (PyObject*)self);
        if (!result) {
            return -1;
        }
        Py_DECREF(result);
    }

    return 0;
}

PyObject* PyGridLayerAPI::ColorLayer_at(PyColorLayerObject* self, PyObject* args, PyObject* kwds) {
    int x, y;
    if (!PyPosition_ParseInt(args, kwds, &x, &y)) {
        return NULL;
    }

    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }

    if (x < 0 || x >= self->data->grid_x || y < 0 || y >= self->data->grid_y) {
        PyErr_SetString(PyExc_IndexError, "Cell coordinates out of bounds");
        return NULL;
    }

    // Return as mcrfpy.Color (#331: direct allocation, no module import per read)
    return PyColor(self->data->at(x, y)).pyObject();
}

PyObject* PyGridLayerAPI::ColorLayer_set(PyColorLayerObject* self, PyObject* args) {
    PyObject* pos_obj;
    PyObject* color_obj;
    if (!PyArg_ParseTuple(args, "OO", &pos_obj, &color_obj)) {
        return NULL;
    }

    // #558: convert BOTH arguments first; the bounds check below must see the layer as it is AFTER
    // any user code (a conversion that re-initialises the layer to 1x1 made it stale).
    int x, y;
    if (!PyPosition_FromObjectInt(pos_obj, &x, &y)) {
        return NULL;
    }
    mcrf::Color color;
    if (!PyColor::to_color(color_obj, color)) return NULL;  // #450

    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }

    if (x < 0 || x >= self->data->grid_x || y < 0 || y >= self->data->grid_y) {
        PyErr_SetString(PyExc_IndexError, "Cell coordinates out of bounds");
        return NULL;
    }

    self->data->at(x, y) = color;
    self->data->markDirty(x, y);  // Mark only the affected chunk
    Py_RETURN_NONE;
}

// =============================================================================
// Subscript protocol: layer[x, y] / layer[x, y] = value
// =============================================================================

// Helper: parse a 2-tuple key into (x, y) ints. Sets TypeError on bad keys.
static bool parse_subscript_key(PyObject* key, int* x, int* y) {
    // The integer position helper: floats floor, out of int range is OverflowError (the old
    // (int)PyLong_AsLong wrapped 2**32 to 0, a valid cell), Vector by type (#540)
    return PyPosition_FromObjectInt(key, x, y, "Layer index");
}

PyObject* PyGridLayerAPI::ColorLayer_subscript(PyColorLayerObject* self, PyObject* key) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }
    int x, y;
    if (!parse_subscript_key(key, &x, &y)) return NULL;

    if (x < 0 || x >= self->data->grid_x || y < 0 || y >= self->data->grid_y) {
        PyErr_Format(PyExc_IndexError,
            "Position (%d, %d) out of bounds for ColorLayer of size (%d, %d)",
            x, y, self->data->grid_x, self->data->grid_y);
        return NULL;
    }

    // Wrap as mcrfpy.Color (#331: direct allocation, no module import per read)
    return PyColor(self->data->at(x, y)).pyObject();
}

int PyGridLayerAPI::ColorLayer_subscript_assign(PyColorLayerObject* self, PyObject* key, PyObject* value) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return -1;
    }
    if (value == nullptr) {
        PyErr_SetString(PyExc_TypeError, "cannot delete ColorLayer cells");
        return -1;
    }
    // #558: convert the key AND the value first; the bounds check must see the layer as it is after
    // any user code (a conversion that re-initialises the layer to 1x1 made the check stale).
    int x, y;
    if (!parse_subscript_key(key, &x, &y)) return -1;
    mcrf::Color color;
    if (!PyColor::to_color(value, color)) return -1;  // #450: was clamp / 1.5->255 / None->White

    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return -1;
    }
    if (x < 0 || x >= self->data->grid_x || y < 0 || y >= self->data->grid_y) {
        PyErr_Format(PyExc_IndexError,
            "Position (%d, %d) out of bounds for ColorLayer of size (%d, %d)",
            x, y, self->data->grid_x, self->data->grid_y);
        return -1;
    }

    self->data->at(x, y) = color;
    self->data->markDirty(x, y);
    return 0;
}

PyMappingMethods PyGridLayerAPI::ColorLayer_mapping_methods = {
    .mp_length = nullptr,
    .mp_subscript = (binaryfunc)PyGridLayerAPI::ColorLayer_subscript,
    .mp_ass_subscript = (objobjargproc)PyGridLayerAPI::ColorLayer_subscript_assign,
};

PyObject* PyGridLayerAPI::ColorLayer_fill(PyColorLayerObject* self, PyObject* args) {
    PyObject* color_obj;
    if (!PyArg_ParseTuple(args, "O", &color_obj)) {
        return NULL;
    }

    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }

    mcrf::Color color;
    if (!PyColor::to_color(color_obj, color)) return NULL;  // #450

    self->data->fill(color);
    Py_RETURN_NONE;
}

// fill_rect's pos/size: the shared position parser, which names the argument in its own
// errors. Whatever it raises (including a user's exception from __len__ / __getitem__)
// propagates untouched.
static bool ParseRectArg(PyObject* obj, const char* name, int* a, int* b) {
    return PyPosition_FromObjectInt(obj, a, b, name);
}

PyObject* PyGridLayerAPI::ColorLayer_fill_rect(PyColorLayerObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"pos", "size", "color", NULL};
    PyObject* pos_obj;
    PyObject* size_obj;
    PyObject* color_obj;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "OOO", const_cast<char**>(kwlist),
                                     &pos_obj, &size_obj, &color_obj)) {
        return NULL;
    }

    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }

    // Parse pos
    int x, y;
    if (!ParseRectArg(pos_obj, "pos", &x, &y)) return NULL;

    // Parse size
    int width, height;
    if (!ParseRectArg(size_obj, "size", &width, &height)) return NULL;

    mcrf::Color color;
    if (!PyColor::to_color(color_obj, color)) return NULL;  // #450

    self->data->fillRect(x, y, width, height, color);
    Py_RETURN_NONE;
}

PyObject* PyGridLayerAPI::ColorLayer_draw_fov(PyColorLayerObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"source", "radius", "fov", "visible", "discovered", "unknown", NULL};
    PyObject* source_obj;
    int radius = -1;  // -1 means use grid's default
    PyObject* fov_obj = Py_None;
    PyObject* visible_obj = nullptr;
    PyObject* discovered_obj = nullptr;
    PyObject* unknown_obj = nullptr;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O|iOOOO", const_cast<char**>(kwlist),
                                     &source_obj, &radius, &fov_obj, &visible_obj, &discovered_obj, &unknown_obj)) {
        return NULL;
    }

    // #558: convert ALL arguments first (each conversion can run user code that detaches the layer
    // from its grid or re-initialises it), THEN validate the layer's state and use it.
    // Source position: the integer position helper (floor, range-checked, Vector by type)
    int source_x, source_y;
    if (!PyPosition_FromObjectInt(source_obj, &source_x, &source_y, "source")) return NULL;

    // FOV algorithm (None = the grid's, resolved below)
    TCOD_fov_algorithm_t algorithm;
    bool was_none = false;
    if (!PyFOV::from_arg(fov_obj, &algorithm, &was_none)) {
        return NULL;
    }

    // Default colors for FOV visualization
    mcrf::Color visible_color(255, 255, 200, 64);   // Light yellow tint
    mcrf::Color discovered_color(128, 128, 128, 128); // Gray
    mcrf::Color unknown_color(0, 0, 0, 255);          // Black

    if (!ParseOptionalColorArg(visible_obj, visible_color)) return NULL;
    if (!ParseOptionalColorArg(discovered_obj, discovered_color)) return NULL;
    if (!ParseOptionalColorArg(unknown_obj, unknown_color)) return NULL;

    // No user code runs from here on.
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }

    GridData* grid = self->data->parent_grid;   // #651: the layer says where it is
    if (!grid) {
        PyErr_SetString(PyExc_RuntimeError, "Layer is not attached to a grid");
        return NULL;
    }

    // Get radius from grid if not specified
    if (radius < 0) {
        radius = grid->fov_radius;
    }
    if (was_none) {
        algorithm = grid->fov_algorithm;
    }

    self->data->drawFOV(source_x, source_y, radius, algorithm, visible_color, discovered_color, unknown_color);
    Py_RETURN_NONE;
}

PyObject* PyGridLayerAPI::ColorLayer_apply_perspective(PyColorLayerObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"entity", "visible", "discovered", "unknown", NULL};
    PyObject* entity_obj;
    PyObject* visible_obj = nullptr;
    PyObject* discovered_obj = nullptr;
    PyObject* unknown_obj = nullptr;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O|OOO", const_cast<char**>(kwlist),
                                     &entity_obj, &visible_obj, &discovered_obj, &unknown_obj)) {
        return NULL;
    }

    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }

    if (!self->data->parent_grid) {   // #651: the layer says where it is
        PyErr_SetString(PyExc_RuntimeError, "Layer is not attached to a grid");
        return NULL;
    }

    if (!PyObject_TypeCheck(entity_obj, &mcrfpydef::PyUIEntityType)) {
        PyErr_SetString(PyExc_TypeError, "entity must be an Entity object");
        return NULL;
    }

    // Get the shared_ptr to the entity
    PyUIEntityObject* py_entity = (PyUIEntityObject*)entity_obj;
    if (!py_entity->data) {
        PyErr_SetString(PyExc_RuntimeError, "Entity has no data");
        return NULL;
    }

    // Parse colors with defaults
    mcrf::Color visible_color(255, 255, 200, 64);
    mcrf::Color discovered_color(100, 100, 100, 128);
    mcrf::Color unknown_color(0, 0, 0, 255);

    if (!ParseOptionalColorArg(visible_obj, visible_color)) return NULL;
    if (!ParseOptionalColorArg(discovered_obj, discovered_color)) return NULL;
    if (!ParseOptionalColorArg(unknown_obj, unknown_color)) return NULL;

    self->data->applyPerspective(py_entity->data, visible_color, discovered_color, unknown_color);
    Py_RETURN_NONE;
}

PyObject* PyGridLayerAPI::ColorLayer_update_perspective(PyColorLayerObject* self, PyObject* args) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }

    if (!self->data->has_perspective) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no perspective binding. Call apply_perspective() first.");
        return NULL;
    }

    self->data->updatePerspective();
    Py_RETURN_NONE;
}

PyObject* PyGridLayerAPI::ColorLayer_clear_perspective(PyColorLayerObject* self, PyObject* args) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }

    self->data->clearPerspective();
    Py_RETURN_NONE;
}

PyObject* PyGridLayerAPI::ColorLayer_apply_hmap_threshold(PyColorLayerObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"source", "range", "color", NULL};
    PyObject* source_obj;
    PyObject* range_obj;
    PyObject* color_obj;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "OOO", const_cast<char**>(kwlist),
                                     &source_obj, &range_obj, &color_obj)) {
        return NULL;
    }

    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }

    // Validate source is a HeightMap
    PyHeightMapObject* hmap;
    if (!IsHeightMapObject(source_obj, &hmap)) {
        PyErr_SetString(PyExc_TypeError, "source must be a HeightMap");
        return NULL;
    }

    // #214 - Check for null heightmap pointer
    if (!hmap->heightmap) {
        PyErr_SetString(PyExc_RuntimeError, "HeightMap is not initialized");
        return NULL;
    }

    if (!ValidateHeightMapSize(hmap, self->data->grid_x, self->data->grid_y)) {
        return NULL;
    }

    // Parse range
    float range_min, range_max;
    if (!ParseRange(range_obj, &range_min, &range_max, "range")) {
        return NULL;
    }

    // Parse color
    mcrf::Color color;
    if (!ParseColorArg(color_obj, color, "color")) {
        return NULL;
    }

    // Apply threshold
    // #558: the conversions above (__float__, colour constructors, the tile-index warning hook) run user
    // code that can re-initialise the layer or the HeightMap, so what was validated before them is
    // stale. Validate AGAIN, with no Python between this and the loops below.
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }
    if (!hmap->heightmap) {
        PyErr_SetString(PyExc_RuntimeError, "HeightMap is not initialized");
        return NULL;
    }
    if (!ValidateHeightMapSize(hmap, self->data->grid_x, self->data->grid_y)) {
        return NULL;
    }

    int width = self->data->grid_x;
    int height = self->data->grid_y;

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float value = TCOD_heightmap_get_value(hmap->heightmap, x, y);
            if (value >= range_min && value <= range_max) {
                self->data->at(x, y) = color;
            }
        }
    }

    self->data->markDirty();

    // Return self for chaining
    Py_INCREF(self);
    return (PyObject*)self;
}

PyObject* PyGridLayerAPI::ColorLayer_apply_gradient(PyColorLayerObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"source", "range", "color_low", "color_high", NULL};
    PyObject* source_obj;
    PyObject* range_obj;
    PyObject* color_low_obj;
    PyObject* color_high_obj;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "OOOO", const_cast<char**>(kwlist),
                                     &source_obj, &range_obj, &color_low_obj, &color_high_obj)) {
        return NULL;
    }

    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }

    // Validate source is a HeightMap
    PyHeightMapObject* hmap;
    if (!IsHeightMapObject(source_obj, &hmap)) {
        PyErr_SetString(PyExc_TypeError, "source must be a HeightMap");
        return NULL;
    }

    // #214 - Check for null heightmap pointer
    if (!hmap->heightmap) {
        PyErr_SetString(PyExc_RuntimeError, "HeightMap is not initialized");
        return NULL;
    }

    if (!ValidateHeightMapSize(hmap, self->data->grid_x, self->data->grid_y)) {
        return NULL;
    }

    // Parse range
    float range_min, range_max;
    if (!ParseRange(range_obj, &range_min, &range_max, "range")) {
        return NULL;
    }

    // Parse colors
    mcrf::Color color_low, color_high;
    if (!ParseColorArg(color_low_obj, color_low, "color_low")) {
        return NULL;
    }
    if (!ParseColorArg(color_high_obj, color_high, "color_high")) {
        return NULL;
    }

    // Apply gradient
    // #558: the conversions above (__float__, colour constructors, the tile-index warning hook) run user
    // code that can re-initialise the layer or the HeightMap, so what was validated before them is
    // stale. Validate AGAIN, with no Python between this and the loops below.
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }
    if (!hmap->heightmap) {
        PyErr_SetString(PyExc_RuntimeError, "HeightMap is not initialized");
        return NULL;
    }
    if (!ValidateHeightMapSize(hmap, self->data->grid_x, self->data->grid_y)) {
        return NULL;
    }

    int width = self->data->grid_x;
    int height = self->data->grid_y;
    float range_span = range_max - range_min;

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float value = TCOD_heightmap_get_value(hmap->heightmap, x, y);
            if (value >= range_min && value <= range_max) {
                // Normalize value within range for interpolation
                float t = (range_span > 0.0f) ? (value - range_min) / range_span : 0.0f;
                self->data->at(x, y) = LerpColor(color_low, color_high, t);
            }
        }
    }

    self->data->markDirty();

    // Return self for chaining
    Py_INCREF(self);
    return (PyObject*)self;
}

PyObject* PyGridLayerAPI::ColorLayer_apply_ranges(PyColorLayerObject* self, PyObject* args) {
    PyObject* source_obj;
    PyObject* ranges_obj;

    if (!PyArg_ParseTuple(args, "OO", &source_obj, &ranges_obj)) {
        return NULL;
    }

    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }

    // Validate source is a HeightMap
    PyHeightMapObject* hmap;
    if (!IsHeightMapObject(source_obj, &hmap)) {
        PyErr_SetString(PyExc_TypeError, "source must be a HeightMap");
        return NULL;
    }

    // #214 - Check for null heightmap pointer
    if (!hmap->heightmap) {
        PyErr_SetString(PyExc_RuntimeError, "HeightMap is not initialized");
        return NULL;
    }

    if (!ValidateHeightMapSize(hmap, self->data->grid_x, self->data->grid_y)) {
        return NULL;
    }

    // Validate ranges is a list
    if (!PyList_Check(ranges_obj)) {
        PyErr_SetString(PyExc_TypeError, "ranges must be a list");
        return NULL;
    }

    // Pre-parse all ranges for validation
    // Each range can be:
    //   ((min, max), (r, g, b[, a])) - fixed color
    //   ((min, max), ((r1, g1, b1[, a1]), (r2, g2, b2[, a2]))) - gradient
    struct ColorRange {
        float min_val, max_val;
        mcrf::Color color_low;
        mcrf::Color color_high;
        bool is_gradient;
    };
    std::vector<ColorRange> ranges;

    Py_ssize_t n_ranges = PyList_Size(ranges_obj);
    for (Py_ssize_t i = 0; i < n_ranges; ++i) {
        PyObject* item = PyList_GetItem(ranges_obj, i);
        if (!item) return NULL;  // the list shrank under us (IndexError is set)
        mcrf::PyRef item_hold = mcrf::hold(item);  // user code in the conversions below may mutate the list (#543)

        if (!PyTuple_Check(item) || PyTuple_Size(item) != 2) {
            PyErr_Format(PyExc_TypeError,
                         "ranges[%zd] must be a ((min, max), color) tuple", i);
            return NULL;
        }

        PyObject* range_tuple = PyTuple_GetItem(item, 0);
        PyObject* color_spec = PyTuple_GetItem(item, 1);

        float min_val, max_val;
        char range_name[32];
        snprintf(range_name, sizeof(range_name), "ranges[%zd] range", i);
        if (!ParseRange(range_tuple, &min_val, &max_val, range_name)) {
            return NULL;
        }

        ColorRange cr;
        cr.min_val = min_val;
        cr.max_val = max_val;

        // A gradient is a pair of colours; a single colour is never a 2-element sequence
        // (a tuple has 3 or 4 channels), so the pair is unambiguous whatever its elements are:
        // tuples, Color objects or colour names (#522).
        bool is_gradient = (PyTuple_Check(color_spec) || PyList_Check(color_spec)) &&
                           PySequence_Size(color_spec) == 2;

        cr.is_gradient = is_gradient;

        if (is_gradient) {
            // Parse as gradient: ((r1,g1,b1), (r2,g2,b2))
            // Both colours held before either is converted: a conversion (__index__) can run user
            // code that mutates color_spec (#543 class).
            PyObject* color_low_obj = PySequence_Fast_GET_ITEM(color_spec, 0);
            PyObject* color_high_obj = PySequence_Fast_GET_ITEM(color_spec, 1);
            mcrf::PyRef color_low_hold = mcrf::hold(color_low_obj);
            mcrf::PyRef color_high_hold = mcrf::hold(color_high_obj);

            char color_name[48];
            snprintf(color_name, sizeof(color_name), "ranges[%zd] color_low", i);
            if (!ParseColorArg(color_low_obj, cr.color_low, color_name)) {
                return NULL;
            }
            snprintf(color_name, sizeof(color_name), "ranges[%zd] color_high", i);
            if (!ParseColorArg(color_high_obj, cr.color_high, color_name)) {
                return NULL;
            }
        } else {
            // Parse as fixed color
            char color_name[48];
            snprintf(color_name, sizeof(color_name), "ranges[%zd] color", i);
            if (!ParseColorArg(color_spec, cr.color_low, color_name)) {
                return NULL;
            }
            cr.color_high = cr.color_low;  // Not used, but set for consistency
        }

        ranges.push_back(cr);
    }

    // Apply all ranges in order (later ranges override)
    // #558: the conversions above (__float__, colour constructors, the tile-index warning hook) run user
    // code that can re-initialise the layer or the HeightMap, so what was validated before them is
    // stale. Validate AGAIN, with no Python between this and the loops below.
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }
    if (!hmap->heightmap) {
        PyErr_SetString(PyExc_RuntimeError, "HeightMap is not initialized");
        return NULL;
    }
    if (!ValidateHeightMapSize(hmap, self->data->grid_x, self->data->grid_y)) {
        return NULL;
    }

    int width = self->data->grid_x;
    int height = self->data->grid_y;

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float value = TCOD_heightmap_get_value(hmap->heightmap, x, y);

            // Check ranges in order, last match wins
            for (const auto& cr : ranges) {
                if (value >= cr.min_val && value <= cr.max_val) {
                    if (cr.is_gradient) {
                        float range_span = cr.max_val - cr.min_val;
                        float t = (range_span > 0.0f) ? (value - cr.min_val) / range_span : 0.0f;
                        self->data->at(x, y) = LerpColor(cr.color_low, cr.color_high, t);
                    } else {
                        self->data->at(x, y) = cr.color_low;
                    }
                }
            }
        }
    }

    self->data->markDirty();

    // Return self for chaining
    Py_INCREF(self);
    return (PyObject*)self;
}

PyObject* PyGridLayerAPI::ColorLayer_get_z_index(PyColorLayerObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }
    return PyLong_FromLong(self->data->z_index);
}

int PyGridLayerAPI::ColorLayer_set_z_index(PyColorLayerObject* self, PyObject* value, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return -1;
    }
    long z = PyLong_AsLong(value);
    if (PyErr_Occurred()) return -1;
    if (z != self->data->z_index) {
        self->data->setZIndex(z);
    }
    return 0;
}

PyObject* PyGridLayerAPI::ColorLayer_get_visible(PyColorLayerObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }
    return PyBool_FromLong(self->data->visible);
}

int PyGridLayerAPI::ColorLayer_set_visible(PyColorLayerObject* self, PyObject* value, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return -1;
    }
    int v = PyObject_IsTrue(value);
    if (v < 0) return -1;
    if (v != self->data->visible) {
        self->data->visible = v;
        // #376: data mutators (fill/set/edit) markDirty(); this setter did not, so
        // hiding or showing a layer left the cached render untouched in both directions.
        self->data->markDirty();
    }
    return 0;
}

PyObject* PyGridLayerAPI::ColorLayer_get_grid_size(PyColorLayerObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }
    return Py_BuildValue("(ii)", self->data->grid_x, self->data->grid_y);
}

PyObject* PyGridLayerAPI::ColorLayer_get_name(PyColorLayerObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }
    return PyUnicode_FromString(self->data->name.c_str());
}

PyObject* PyGridLayerAPI::ColorLayer_get_grid(PyColorLayerObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }

    // Check actual parent_grid pointer - it may have been cleared by name collision handling
    if (!self->data->parent_grid) {
        // Sync Python wrapper's state if the C++ layer was unlinked externally
        self->grid.reset();
        Py_RETURN_NONE;
    }

    // #651: the wrapper's reference does not own the grid; a grid that is gone is no grid.
    auto grid = self->grid.lock();
    if (!grid) {
        Py_RETURN_NONE;
    }

    // Returns the live cached wrapper if one exists (preserves identity: layer.grid is layer.grid)
    return mcrf::to_python(grid);
}

// #588: `layer.grid = value` for every layer type (ColorLayer, TileLayer, TerminalLayer).
// Everything is checked before anything changes, so a raise leaves the layer where it was.
// The C++ layer's parent_grid, not the wrapper's `grid`, says where the layer is: a same-named
// layer evicts it without the wrapper knowing.
template <class Wrapper>
static int set_layer_grid(Wrapper* self, PyObject* value)
{
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return -1;
    }

    // None (or del) - unlink from the current grid
    if (value == Py_None || value == NULL) {
        if (GridData* old = self->data->parent_grid) old->removeLayer(self->data);
        self->grid.reset();
        return 0;
    }

    // Validate it's a Grid (GridView) or internal _GridData
    std::shared_ptr<GridData> target_grid;
    if (PyObject_TypeCheck(value, &mcrfpydef::PyUIGridViewType)) {
        auto* pyview = (PyUIGridViewObject*)value;
        if (pyview->data->grid_data) {
            target_grid = std::static_pointer_cast<GridData>(pyview->data->grid_data);
        }
    } else if (PyObject_TypeCheck(value, &mcrfpydef::PyGridDataType)) {
        target_grid = ((PyGridDataObject*)value)->data;
    } else {
        PyErr_SetString(PyExc_TypeError, "grid must be a Grid object or None");
        return -1;
    }
    if (!target_grid) {
        PyErr_SetString(PyExc_RuntimeError, "Grid has no data");
        return -1;
    }

    if (self->data->parent_grid != target_grid.get()) {
        if (PyGridData::check_layer_join(*target_grid, *self->data) < 0) return -1;
        if (GridData* old = self->data->parent_grid) old->removeLayer(self->data);
        PyGridData::join_layer(target_grid, self->data);
    }
    self->grid = target_grid;
    // #454: a TileLayer with no texture keeps none; it draws with the grid's.
    return 0;
}

int PyGridLayerAPI::ColorLayer_set_grid(PyColorLayerObject* self, PyObject* value, void* closure) {
    return set_layer_grid(self, value);
}

PyObject* PyGridLayerAPI::ColorLayer_repr(PyColorLayerObject* self) {
    std::ostringstream ss;
    if (!self->data) {
        ss << "<ColorLayer (invalid)>";
    } else {
        ss << "<ColorLayer";
        if (!self->data->name.empty()) {
            ss << " '" << self->data->name << "'";
        }
        ss << " z_index=" << self->data->z_index
           << " size=(" << self->data->grid_x << "x" << self->data->grid_y << ")"
           << " visible=" << (self->data->visible ? "True" : "False") << ">";
    }
    return PyUnicode_FromString(ss.str().c_str());
}

// =============================================================================
// Python API - TileLayer
// =============================================================================

PyMethodDef PyGridLayerAPI::TileLayer_methods[] = {
    {"animate", (PyCFunction)layer_animate<PyTileLayerObject>, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(TileLayer, animate, MCRF_LAYER_ANIMATE_BODY)},
    {"edit", (PyCFunction)PyGridLayerAPI::TileLayer_edit, METH_NOARGS,
     MCRF_METHOD(TileLayer, edit,
         MCRF_SIG("()", "context manager"),
         MCRF_DESC("Context manager yielding a zero-copy, writable view of the layer's "
                   "tile indices with shape (height, width), dtype int32 (-1 = no tile). "
                   "Writes to the view alias the layer's storage (no copy). On exit the "
                   "whole layer is invalidated and re-rendered.")
         MCRF_NOTE("Use as `with layer.edit() as view:` -- e.g. np.asarray(view)[...] = ....")
         MCRF_LINK("docs/api-stability.md", "Bulk-edit convention (#328)")
     )},
    {"at", (PyCFunction)PyGridLayerAPI::TileLayer_at, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(TileLayer, at,
         MCRF_SIG("(pos: tuple | Vector) or (x: int, y: int)", "int"),
         MCRF_DESC("Get the tile index at a cell position. Returns -1 if no tile is set.")
         MCRF_ARGS_START
         MCRF_ARG("pos", "Cell as (x, y) tuple, list, or Vector (fractions are floored); or pass x and y separately")
         MCRF_RETURNS("Tile index at the specified cell, or -1 if empty")
         MCRF_RAISES("IndexError", "If coordinates are out of bounds")
     )},
    {"set", (PyCFunction)PyGridLayerAPI::TileLayer_set, METH_VARARGS,
     MCRF_METHOD(TileLayer, set,
         MCRF_SIG("(pos, index: int)", "None"),
         MCRF_DESC("Set the tile index at a cell position. Use -1 to clear the tile.")
         MCRF_ARGS_START
         MCRF_ARG("pos", "Cell as (x, y) tuple, list, or Vector (fractions are floored)")
         MCRF_ARG("index", "Tile index (-1 for no tile)")
         MCRF_RAISES("IndexError", "If coordinates are out of bounds")
         MCRF_NOTE("Any int is stored. An index outside 0 to sprite_count-1 is not rendered (like -1); one above the highest sprite index of a known texture also warns (TextureWarning).")
     )},
    {"fill", (PyCFunction)PyGridLayerAPI::TileLayer_fill, METH_VARARGS,
     MCRF_METHOD(TileLayer, fill,
         MCRF_SIG("(index: int)", "None"),
         MCRF_DESC("Fill the entire layer with the specified tile index.")
         MCRF_ARGS_START
         MCRF_ARG("index", "Tile index to fill with (-1 for no tile)")
         MCRF_NOTE("Any int is stored. An index outside 0 to sprite_count-1 is not rendered (like -1); one above the highest sprite index of a known texture also warns (TextureWarning).")
     )},
    {"fill_rect", (PyCFunction)PyGridLayerAPI::TileLayer_fill_rect, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(TileLayer, fill_rect,
         MCRF_SIG("(pos: tuple, size: tuple, index: int)", "None"),
         MCRF_DESC("Fill a rectangular region with a tile index.")
         MCRF_ARGS_START
         MCRF_ARG("pos", "Top-left corner: (x, y) tuple, list or Vector")
         MCRF_ARG("size", "Dimensions: (width, height) tuple, list or Vector")
         MCRF_ARG("index", "Tile index to fill with (-1 for no tile)")
         MCRF_NOTE("Any int is stored. An index outside 0 to sprite_count-1 is not rendered (like -1); one above the highest sprite index of a known texture also warns (TextureWarning).")
     )},
    {"apply_threshold", (PyCFunction)PyGridLayerAPI::TileLayer_apply_threshold, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(TileLayer, apply_threshold,
         MCRF_SIG("(source: HeightMap, range: tuple, tile: int)", "TileLayer"),
         MCRF_DESC("Set a tile index for cells where the HeightMap value falls within a range.")
         MCRF_ARGS_START
         MCRF_ARG("source", "Source heightmap (must match layer dimensions)")
         MCRF_ARG("range", "Value range as (min, max) inclusive")
         MCRF_ARG("tile", "Tile index to set for cells in range")
         MCRF_RETURNS("self for method chaining")
         MCRF_NOTE("Any int is stored. An index outside 0 to sprite_count-1 is not rendered (like -1); one above the highest sprite index of a known texture also warns (TextureWarning).")
     )},
    {"apply_ranges", (PyCFunction)PyGridLayerAPI::TileLayer_apply_ranges, METH_VARARGS,
     MCRF_METHOD(TileLayer, apply_ranges,
         MCRF_SIG("(source: HeightMap, ranges: list)", "TileLayer"),
         MCRF_DESC("Apply multiple tile assignments from a HeightMap in a single pass. Later ranges override earlier ones if overlapping.")
         MCRF_ARGS_START
         MCRF_ARG("source", "Source heightmap (must match layer dimensions)")
         MCRF_ARG("ranges", "List of ((min, max), tile_index) tuples")
         MCRF_RETURNS("self for method chaining")
         MCRF_NOTE("Any int is stored. An index outside 0 to sprite_count-1 is not rendered (like -1); one above the highest sprite index of a known texture also warns (TextureWarning).")
         MCRF_NOTE("Cells not matching any range are left unchanged.")
     )},
    {NULL}
};

PyGetSetDef PyGridLayerAPI::TileLayer_getsetters[] = {
    {"z_index", (getter)PyGridLayerAPI::TileLayer_get_z_index,
                (setter)PyGridLayerAPI::TileLayer_set_z_index,
     MCRF_PROPERTY(z_index, "Layer z-order (int). Negative values render below entities."), NULL},
    {"visible", (getter)PyGridLayerAPI::TileLayer_get_visible,
                (setter)PyGridLayerAPI::TileLayer_set_visible,
     MCRF_PROPERTY(visible, "Whether the layer is rendered (bool)."), NULL},
    {"offset", (getter)layer_get_offset<PyTileLayerObject>, (setter)layer_set_offset<PyTileLayerObject>,
     MCRF_PROPERTY(offset, MCRF_LAYER_OFFSET_TEXT), NULL},
    {"texture", (getter)PyGridLayerAPI::TileLayer_get_texture,
                (setter)PyGridLayerAPI::TileLayer_set_texture,
     MCRF_PROPERTY(texture, "This layer's own tile atlas (Texture | None). None: it draws with its grid's texture, looked up each time it's drawn. Assign None to inherit again."), NULL},
    {"grid_size", (getter)PyGridLayerAPI::TileLayer_get_grid_size, NULL,
     MCRF_PROPERTY(grid_size, "Layer dimensions as (width, height) tuple (tuple, read-only)."), NULL},
    {"name", (getter)PyGridLayerAPI::TileLayer_get_name, NULL,
     MCRF_PROPERTY(name, "Layer name (str, read-only). Used for Grid.layer(name) lookup."), NULL},
    {"grid", (getter)PyGridLayerAPI::TileLayer_get_grid,
             (setter)PyGridLayerAPI::TileLayer_set_grid,
     MCRF_PROPERTY(grid, "Parent Grid or None (Grid | None). Setting manages layer association and handles lazy allocation."), NULL},
    {NULL}
};

int PyGridLayerAPI::TileLayer_init(PyTileLayerObject* self, PyObject* args, PyObject* kwds) {
    // 1.0 API freeze: positional order is now (name, z_index, ...).
    static const char* kwlist[] = {"name", "z_index", "texture", "grid_size", "grid", NULL};
    int z_index = -1;
    const char* name_str = nullptr;
    PyObject* texture_obj = nullptr;
    PyObject* grid_size_obj = nullptr;
    PyObject* grid_obj = nullptr;
    int grid_x = 0, grid_y = 0;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|ziOOO", const_cast<char**>(kwlist),
                                     &name_str, &z_index, &texture_obj, &grid_size_obj, &grid_obj)) {
        return -1;
    }

    // Validate grid kwarg type up-front (before allocating data).
    if (grid_obj && grid_obj != Py_None &&
        !PyObject_TypeCheck(grid_obj, &mcrfpydef::PyGridDataType) &&
        !PyObject_TypeCheck(grid_obj, &mcrfpydef::PyUIGridViewType)) {
        PyErr_SetString(PyExc_TypeError, "grid must be a mcrfpy.Grid instance");
        return -1;
    }

    // Parse texture
    std::shared_ptr<PyTexture> texture;
    if (texture_obj && texture_obj != Py_None) {
        if (PyObject_TypeCheck(texture_obj, &mcrfpydef::PyTextureType)) {
            texture = ((PyTextureObject*)texture_obj)->data;
        } else {
            PyErr_SetString(PyExc_TypeError, "texture must be a Texture object");
            return -1;
        }
    }

    // Parse grid_size if provided
    if (grid_size_obj && grid_size_obj != Py_None) {
        // the integer position helper: out of int range is OverflowError (the old long -> int
        // assignment wrapped 2**32 + 3 to 3), floats floor, held references (#540)
        if (!PyPosition_FromObjectInt(grid_size_obj, &grid_x, &grid_y, "grid_size")) return -1;

        // Positive, like Grid(grid_size=): a negative size used to be accepted and fill() "worked" on it
        if (grid_x < 0 || grid_y < 0) {
            PyErr_SetString(PyExc_ValueError, "TileLayer dimensions cannot be negative (0 means size from the grid)");
            return -1;
        }

        // #212 - Validate against GRID_MAX
        if (grid_x > GRID_MAX || grid_y > GRID_MAX) {
            PyErr_Format(PyExc_ValueError,
                "TileLayer dimensions cannot exceed %d (got %dx%d)",
                GRID_MAX, grid_x, grid_y);
            return -1;
        }
    }

    // Create the layer
    // #430: a re-run __init__ replaces the layer; the old one (possibly still in a
    // grid) must no longer resolve to this wrapper.
    if (self->data && self->data->serial_number != 0) {
        mcrf::unregister_wrapper(self->data->serial_number);
    }
    if (self->data) self->data->syncIdentityPin(false);   // #651: nor be pinned to it
    self->data = std::make_shared<TileLayer>(z_index, grid_x, grid_y, nullptr, texture);
    if (name_str) {
        self->data->name = name_str;
    }
    self->grid.reset();

    // #430: this wrapper is THE Python object for the new layer, so grid.layer(name)
    // and grid.layers return it.
    if (mcrf::register_wrapper(self->data->serial_number, (PyObject*)self) < 0) return -1;

    // Auto-attach to grid via grid.add_layer(self) if grid= was supplied.
    if (grid_obj && grid_obj != Py_None) {
        PyObject* result = PyObject_CallMethod(grid_obj, "add_layer", "O", (PyObject*)self);
        if (!result) {
            return -1;
        }
        Py_DECREF(result);
    }

    return 0;
}

PyObject* PyGridLayerAPI::TileLayer_at(PyTileLayerObject* self, PyObject* args, PyObject* kwds) {
    int x, y;
    if (!PyPosition_ParseInt(args, kwds, &x, &y)) {
        return NULL;
    }

    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }

    if (x < 0 || x >= self->data->grid_x || y < 0 || y >= self->data->grid_y) {
        PyErr_SetString(PyExc_IndexError, "Cell coordinates out of bounds");
        return NULL;
    }

    self->data->prepareRead();  // #550: a TerminalLayer refreshes from its emulator
    return PyLong_FromLong(self->data->at(x, y));
}

// Tile indices (#524, reversing part of #521): a layer stores ANY int (it does not know what
// its values mean: it may stage a DiscreteMap, or be filled with its texture removed). An index
// outside 0..sprite_count-1 is simply not rendered. A value ABOVE the highest sprite index of
// the texture the layer would draw with is probably a mistake, so it warns (TextureWarning),
// once per call, on the write only (no scan at bind time). Returns false when the warning
// is raised as an exception (-W error).
static bool WarnTileIndexAbove(const TileLayer& layer, long long highest_written) {
    std::shared_ptr<PyTexture> tex = layer.drawTexture();
    if (!tex) return true;
    long long count = tex->getSpriteCount();
    if (highest_written < count) return true;
    return PyErr_WarnFormat(McRFPy_API::texture_warning, 2,
                            "tile index %lld is above the highest sprite index (%lld) of the "
                            "layer's texture (%lld sprites); it will not be rendered",
                            highest_written, count - 1, count) == 0;
}

// An index must fit the C int a layer stores: OverflowError otherwise.
static bool TileIndexToInt(long long value, int* out) {
    if (value < INT_MIN || value > INT_MAX) {
        PyErr_Format(PyExc_OverflowError, "tile index %lld does not fit in a C int", value);
        return false;
    }
    *out = (int)value;
    return true;
}

PyObject* PyGridLayerAPI::TileLayer_set(PyTileLayerObject* self, PyObject* args) {
    if (is_terminal(self)) return TerminalLayerAPI::py_set((PyObject*)self, args);
    PyObject* pos_obj;
    int index;
    if (!PyArg_ParseTuple(args, "Oi", &pos_obj, &index)) {
        return NULL;
    }

    int x, y;
    if (!PyPosition_FromObjectInt(pos_obj, &x, &y)) {
        return NULL;
    }

    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }

    if (x < 0 || x >= self->data->grid_x || y < 0 || y >= self->data->grid_y) {
        PyErr_SetString(PyExc_IndexError, "Cell coordinates out of bounds");
        return NULL;
    }

    if (!WarnTileIndexAbove(*self->data, index)) return NULL;
    // #558: the warning hook is user code (warnings.showwarning / a filter); it can re-initialise the
    // layer, so the bounds check above is stale: check again before writing.
    if (!self->data || x >= self->data->grid_x || y >= self->data->grid_y) {
        PyErr_SetString(PyExc_IndexError, "Cell coordinates out of bounds");
        return NULL;
    }
    self->data->at(x, y) = index;
    self->data->markDirty(x, y);  // Mark only the affected chunk
    Py_RETURN_NONE;
}

// =============================================================================
// TileLayer subscript: tl[x, y] / tl[x, y] = index
// =============================================================================

PyObject* PyGridLayerAPI::TileLayer_subscript(PyTileLayerObject* self, PyObject* key) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }
    int x, y;
    if (!parse_subscript_key(key, &x, &y)) return NULL;

    if (x < 0 || x >= self->data->grid_x || y < 0 || y >= self->data->grid_y) {
        PyErr_Format(PyExc_IndexError,
            "Position (%d, %d) out of bounds for TileLayer of size (%d, %d)",
            x, y, self->data->grid_x, self->data->grid_y);
        return NULL;
    }

    self->data->prepareRead();  // #550
    return PyLong_FromLong(self->data->at(x, y));
}

int PyGridLayerAPI::TileLayer_subscript_assign(PyTileLayerObject* self, PyObject* key, PyObject* value) {
    if (is_terminal(self)) return TerminalLayerAPI::py_ass_subscript((PyObject*)self, key, value);
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return -1;
    }
    if (value == nullptr) {
        PyErr_SetString(PyExc_TypeError, "cannot delete TileLayer cells");
        return -1;
    }
    int x, y;
    if (!parse_subscript_key(key, &x, &y)) return -1;

    if (x < 0 || x >= self->data->grid_x || y < 0 || y >= self->data->grid_y) {
        PyErr_Format(PyExc_IndexError,
            "Position (%d, %d) out of bounds for TileLayer of size (%d, %d)",
            x, y, self->data->grid_x, self->data->grid_y);
        return -1;
    }

    if (!PyLong_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "tile index must be an int");
        return -1;
    }
    int overflow = 0;
    long long index = PyLong_AsLongLongAndOverflow(value, &overflow);
    if (overflow) {
        PyErr_SetString(PyExc_OverflowError, "tile index does not fit in a C int");
        return -1;
    }
    if (index == -1 && PyErr_Occurred()) return -1;
    int stored;
    if (!TileIndexToInt(index, &stored)) return -1;
    if (!WarnTileIndexAbove(*self->data, stored)) return -1;
    // #558: the warning hook is user code and can re-initialise the layer: check again before writing
    if (!self->data || x >= self->data->grid_x || y >= self->data->grid_y) {
        PyErr_SetString(PyExc_IndexError, "Cell coordinates out of bounds");
        return -1;
    }

    self->data->at(x, y) = stored;
    self->data->markDirty(x, y);
    return 0;
}

PyMappingMethods PyGridLayerAPI::TileLayer_mapping_methods = {
    .mp_length = nullptr,
    .mp_subscript = (binaryfunc)PyGridLayerAPI::TileLayer_subscript,
    .mp_ass_subscript = (objobjargproc)PyGridLayerAPI::TileLayer_subscript_assign,
};

PyObject* PyGridLayerAPI::TileLayer_fill(PyTileLayerObject* self, PyObject* args) {
    if (is_terminal(self)) return TerminalLayerAPI::py_fill((PyObject*)self, args);
    int index;
    if (!PyArg_ParseTuple(args, "i", &index)) {
        return NULL;
    }

    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }

    if (!WarnTileIndexAbove(*self->data, index)) return NULL;
    self->data->fill(index);
    Py_RETURN_NONE;
}

PyObject* PyGridLayerAPI::TileLayer_fill_rect(PyTileLayerObject* self, PyObject* args, PyObject* kwds) {
    if (is_terminal(self)) return TerminalLayerAPI::py_fill_rect((PyObject*)self, args, kwds);
    static const char* kwlist[] = {"pos", "size", "index", NULL};
    PyObject* pos_obj;
    PyObject* size_obj;
    int tile_index;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "OOi", const_cast<char**>(kwlist),
                                     &pos_obj, &size_obj, &tile_index)) {
        return NULL;
    }

    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }

    // Parse pos
    int x, y;
    if (!ParseRectArg(pos_obj, "pos", &x, &y)) return NULL;

    // Parse size
    int width, height;
    if (!ParseRectArg(size_obj, "size", &width, &height)) return NULL;

    if (!WarnTileIndexAbove(*self->data, tile_index)) return NULL;
    self->data->fillRect(x, y, width, height, tile_index);
    Py_RETURN_NONE;
}

PyObject* PyGridLayerAPI::TileLayer_apply_threshold(PyTileLayerObject* self, PyObject* args, PyObject* kwds) {
    if (is_terminal(self)) return TerminalLayerAPI::py_apply_threshold((PyObject*)self, args, kwds);
    return TileLayer_apply_threshold_impl(self, args, kwds);
}

PyObject* PyGridLayerAPI::TileLayer_apply_ranges(PyTileLayerObject* self, PyObject* args) {
    if (is_terminal(self)) return TerminalLayerAPI::py_apply_ranges((PyObject*)self, args);
    return TileLayer_apply_ranges_impl(self, args);
}

PyObject* PyGridLayerAPI::TileLayer_apply_threshold_impl(PyTileLayerObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"source", "range", "tile", NULL};
    PyObject* source_obj;
    PyObject* range_obj;
    int tile_index;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "OOi", const_cast<char**>(kwlist),
                                     &source_obj, &range_obj, &tile_index)) {
        return NULL;
    }

    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }

    // Validate source is a HeightMap
    PyHeightMapObject* hmap;
    if (!IsHeightMapObject(source_obj, &hmap)) {
        PyErr_SetString(PyExc_TypeError, "source must be a HeightMap");
        return NULL;
    }

    // #214 - Check for null heightmap pointer
    if (!hmap->heightmap) {
        PyErr_SetString(PyExc_RuntimeError, "HeightMap is not initialized");
        return NULL;
    }

    if (!ValidateHeightMapSize(hmap, self->data->grid_x, self->data->grid_y)) {
        return NULL;
    }

    // Parse range
    float range_min, range_max;
    if (!ParseRange(range_obj, &range_min, &range_max, "range")) {
        return NULL;
    }

    if (!WarnTileIndexAbove(*self->data, tile_index)) return NULL;

    // Apply threshold
    // #558: the conversions above (__float__, colour constructors, the tile-index warning hook) run user
    // code that can re-initialise the layer or the HeightMap, so what was validated before them is
    // stale. Validate AGAIN, with no Python between this and the loops below.
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }
    if (!hmap->heightmap) {
        PyErr_SetString(PyExc_RuntimeError, "HeightMap is not initialized");
        return NULL;
    }
    if (!ValidateHeightMapSize(hmap, self->data->grid_x, self->data->grid_y)) {
        return NULL;
    }

    int width = self->data->grid_x;
    int height = self->data->grid_y;

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float value = TCOD_heightmap_get_value(hmap->heightmap, x, y);
            if (value >= range_min && value <= range_max) {
                self->data->at(x, y) = tile_index;
            }
        }
    }

    self->data->markDirty();

    // Return self for chaining
    Py_INCREF(self);
    return (PyObject*)self;
}

PyObject* PyGridLayerAPI::TileLayer_apply_ranges_impl(PyTileLayerObject* self, PyObject* args) {
    PyObject* source_obj;
    PyObject* ranges_obj;

    if (!PyArg_ParseTuple(args, "OO", &source_obj, &ranges_obj)) {
        return NULL;
    }

    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }

    // Validate source is a HeightMap
    PyHeightMapObject* hmap;
    if (!IsHeightMapObject(source_obj, &hmap)) {
        PyErr_SetString(PyExc_TypeError, "source must be a HeightMap");
        return NULL;
    }

    // #214 - Check for null heightmap pointer
    if (!hmap->heightmap) {
        PyErr_SetString(PyExc_RuntimeError, "HeightMap is not initialized");
        return NULL;
    }

    if (!ValidateHeightMapSize(hmap, self->data->grid_x, self->data->grid_y)) {
        return NULL;
    }

    // Validate ranges is a list
    if (!PyList_Check(ranges_obj)) {
        PyErr_SetString(PyExc_TypeError, "ranges must be a list");
        return NULL;
    }

    // Pre-parse all ranges for validation
    struct TileRange {
        float min_val, max_val;
        int tile_index;
    };
    std::vector<TileRange> ranges;
    long long highest = -1;  // for the single above-the-texture warning (#524)

    Py_ssize_t n_ranges = PyList_Size(ranges_obj);
    for (Py_ssize_t i = 0; i < n_ranges; ++i) {
        PyObject* item = PyList_GetItem(ranges_obj, i);
        if (!item) return NULL;  // the list shrank under us (IndexError is set)
        mcrf::PyRef item_hold = mcrf::hold(item);  // user code in the conversions below may mutate the list (#543)

        if (!PyTuple_Check(item) || PyTuple_Size(item) != 2) {
            PyErr_Format(PyExc_TypeError,
                         "ranges[%zd] must be a ((min, max), tile) tuple", i);
            return NULL;
        }

        PyObject* range_tuple = PyTuple_GetItem(item, 0);
        PyObject* tile_obj = PyTuple_GetItem(item, 1);

        float min_val, max_val;
        char range_name[32];
        snprintf(range_name, sizeof(range_name), "ranges[%zd] range", i);
        if (!ParseRange(range_tuple, &min_val, &max_val, range_name)) {
            return NULL;
        }

        if (!PyLong_Check(tile_obj)) {
            PyErr_Format(PyExc_TypeError, "ranges[%zd] tile must be an integer", i);
            return NULL;
        }
        int overflow = 0;
        long long tile_value = PyLong_AsLongLongAndOverflow(tile_obj, &overflow);
        if (overflow) {
            PyErr_Format(PyExc_OverflowError, "ranges[%zd] tile index does not fit in a C int", i);
            return NULL;
        }
        int tile_index;
        if (!TileIndexToInt(tile_value, &tile_index)) return NULL;
        highest = std::max(highest, tile_value);

        ranges.push_back({min_val, max_val, tile_index});
    }

    if (!WarnTileIndexAbove(*self->data, highest)) return NULL;

    // Apply all ranges in order (later ranges override)
    // #558: the conversions above (__float__, colour constructors, the tile-index warning hook) run user
    // code that can re-initialise the layer or the HeightMap, so what was validated before them is
    // stale. Validate AGAIN, with no Python between this and the loops below.
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }
    if (!hmap->heightmap) {
        PyErr_SetString(PyExc_RuntimeError, "HeightMap is not initialized");
        return NULL;
    }
    if (!ValidateHeightMapSize(hmap, self->data->grid_x, self->data->grid_y)) {
        return NULL;
    }

    int width = self->data->grid_x;
    int height = self->data->grid_y;

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float value = TCOD_heightmap_get_value(hmap->heightmap, x, y);

            // Check ranges in order, last match wins
            for (const auto& range : ranges) {
                if (value >= range.min_val && value <= range.max_val) {
                    self->data->at(x, y) = range.tile_index;
                }
            }
        }
    }

    self->data->markDirty();

    // Return self for chaining
    Py_INCREF(self);
    return (PyObject*)self;
}

PyObject* PyGridLayerAPI::TileLayer_get_z_index(PyTileLayerObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }
    return PyLong_FromLong(self->data->z_index);
}

int PyGridLayerAPI::TileLayer_set_z_index(PyTileLayerObject* self, PyObject* value, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return -1;
    }
    long z = PyLong_AsLong(value);
    if (PyErr_Occurred()) return -1;
    if (z != self->data->z_index) {
        self->data->setZIndex(z);
    }
    return 0;
}

PyObject* PyGridLayerAPI::TileLayer_get_visible(PyTileLayerObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }
    return PyBool_FromLong(self->data->visible);
}

int PyGridLayerAPI::TileLayer_set_visible(PyTileLayerObject* self, PyObject* value, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return -1;
    }
    int v = PyObject_IsTrue(value);
    if (v < 0) return -1;
    if (v != self->data->visible) {
        self->data->visible = v;
        self->data->markDirty();  // #376: see ColorLayer_set_visible
    }
    return 0;
}

PyObject* PyGridLayerAPI::TileLayer_get_texture(PyTileLayerObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }

    // #430: cache-aware, so this is the very Texture the user passed in.
    return PyTexture::pyobject_for(self->data->texture);
}

int PyGridLayerAPI::TileLayer_set_texture(PyTileLayerObject* self, PyObject* value, void* closure) {
    if (is_terminal(self)) return TerminalLayerAPI::py_set_texture((PyObject*)self, value);
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return -1;
    }

    if (value == Py_None) {
        self->data->texture.reset();
        self->data->markDirty();  // Mark ALL chunks for re-render (texture change affects all)
        return 0;
    }

    if (!PyObject_TypeCheck(value, &mcrfpydef::PyTextureType)) {
        PyErr_SetString(PyExc_TypeError, "texture must be a Texture object or None");
        return -1;
    }

    self->data->texture = ((PyTextureObject*)value)->data;
    self->data->markDirty();  // Mark ALL chunks for re-render (texture change affects all)
    return 0;
}

PyObject* PyGridLayerAPI::TileLayer_get_grid_size(PyTileLayerObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }
    return Py_BuildValue("(ii)", self->data->grid_x, self->data->grid_y);
}

PyObject* PyGridLayerAPI::TileLayer_get_name(PyTileLayerObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }
    return PyUnicode_FromString(self->data->name.c_str());
}

PyObject* PyGridLayerAPI::TileLayer_get_grid(PyTileLayerObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
        return NULL;
    }

    // Check actual parent_grid pointer - it may have been cleared by name collision handling
    if (!self->data->parent_grid) {
        // Sync Python wrapper's state if the C++ layer was unlinked externally
        self->grid.reset();
        Py_RETURN_NONE;
    }

    // #651: the wrapper's reference does not own the grid; a grid that is gone is no grid.
    auto grid = self->grid.lock();
    if (!grid) {
        Py_RETURN_NONE;
    }

    // Returns the live cached wrapper if one exists (preserves identity: layer.grid is layer.grid)
    return mcrf::to_python(grid);
}

int PyGridLayerAPI::TileLayer_set_grid(PyTileLayerObject* self, PyObject* value, void* closure) {
    return set_layer_grid(self, value);
}

PyObject* PyGridLayerAPI::TileLayer_repr(PyTileLayerObject* self) {
    std::ostringstream ss;
    if (!self->data) {
        ss << "<TileLayer (invalid)>";
    } else {
        ss << "<TileLayer";
        if (!self->data->name.empty()) {
            ss << " '" << self->data->name << "'";
        }
        ss << " z_index=" << self->data->z_index
           << " size=(" << self->data->grid_x << "x" << self->data->grid_y << ")"
           << " visible=" << (self->data->visible ? "True" : "False")
           << " texture=" << (self->data->texture ? "set" : "None") << ">";
    }
    return PyUnicode_FromString(ss.str().c_str());
}
