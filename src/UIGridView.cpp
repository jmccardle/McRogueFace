// UIGridView.cpp - Rendering view for GridData (#252)
#include "UIGridView.h"
#include <cfloat>
#include "PyWrap.h"
#include "UICollection.h"  // #430: UICollection::pyobject_for (GridView.children)
#include "PyGridData.h"
#include "UIGridPoint.h"
#include "UIEntity.h"
#include "GameEngine.h"
#include "McRFPy_API.h"
#include "Resources.h"
#include "Profiler.h"
#include "PyShader.h"
#include "PyTexture.h"
#include "PyUniformCollection.h"
#include "PyPositionHelper.h"
#include "PyVector.h"
#include "PythonObjectCache.h"
#include "PySceneObject.h"  // parent= kwarg: Scene is a valid parent type
#include "McRFPy_Doc.h"
#include "PyMouseButton.h"  // #355 - MouseButton enum for cell click args
#include "PyInputState.h"   // #355 - InputState enum for cell click args
#include <cmath>
#include <algorithm>

UIGridView::UIGridView()
{
    renderTexture.create(1, 1);
    renderTextureSize = {1, 1};
    output.setTextureRect(sf::IntRect(0, 0, 0, 0));
    output.setPosition(0, 0);
    output.setTexture(renderTexture.getTexture());
    box.setSize(sf::Vector2f(256, 256));
    box.setFillColor(sf::Color(0, 0, 0, 0));
    children = std::make_shared<std::vector<std::shared_ptr<UIDrawable>>>();  // #364
}

UIGridView::~UIGridView() {
    // #373: drop the Python-identity pins of our overlay children before the vector dies
    UIDrawable::releaseChildPins(children);

    // #362: drop ourselves from the GridData's view registry. This is the only
    // place guaranteed to run exactly once per view: tp_dealloc's unregister is
    // gated on data.use_count() <= 1 (the #251 pattern), so a view that outlives
    // its Python wrapper -- the normal case, when the scene holds the last ref --
    // would otherwise leave an expired weak_ptr in `views` forever. markDirty()
    // walks that vector on every entity move.
    if (grid_data) {
        grid_data->unregisterView(this);
    }

    // #348: release the persistent internal-Grid wrapper, unless the interpreter
    // is already gone (#468: mcrf::python_alive()).
    if (cached_grid_wrapper && mcrf::python_alive()) {
        PyGILState_STATE gstate = PyGILState_Ensure();
        Py_DECREF(cached_grid_wrapper);
        PyGILState_Release(gstate);
    }
    cached_grid_wrapper = nullptr;
}

PyObjectsEnum UIGridView::derived_type()
{
    return PyObjectsEnum::UIGRIDVIEW;
}

void UIGridView::ensureRenderTextureSize()
{
    sf::Vector2u resolution{1920, 1080};
    if (Resources::game) {
        resolution = Resources::game->getGameResolution();
    }
    unsigned int required_w = std::min(resolution.x, 4096u);
    unsigned int required_h = std::min(resolution.y, 4096u);

    if (renderTextureSize.x != required_w || renderTextureSize.y != required_h) {
        renderTexture.create(required_w, required_h);
        renderTextureSize = {required_w, required_h};
        output.setTexture(renderTexture.getTexture());
    }
}

sf::FloatRect UIGridView::get_bounds() const
{
    return sf::FloatRect(box.getPosition(), box.getSize());
}

void UIGridView::move(float dx, float dy)
{
    box.move(dx, dy);
    position += sf::Vector2f(dx, dy);
}

void UIGridView::resize(float w, float h)
{
    size_follows_map = false;   // #453: the size was chosen
    applySize(w, h);
}

void UIGridView::applySize(float w, float h)
{
    box.setSize(sf::Vector2f(w, h));
    // #532 (#530 residual): the default camera keeps cell (0,0) at the top-left for the new size.
    if (camera_is_default) applyDefaultCamera();

    // #364: aligned children re-anchor against the widget's new bounds. This ran in
    // PyGridData::resize before children moved to the view; it belongs here now.
    if (children) {
        for (auto& child : *children) {
            if (child->getAlignment() != AlignmentType::NONE) {
                child->applyAlignment();
            }
        }
    }
}

void UIGridView::onPositionChanged()
{
    // #355: UIDrawable::set_pos/set_float_member write `position` and call this;
    // without it the rendered box (and every hit test derived from it) stayed at
    // the construction-time origin.
    box.setPosition(position);
}

// float / double -> int for the camera arithmetic in render() and localToGridWorld(). The camera
// invariant (see cameraOk below) keeps every such value inside int range for any state reachable from
// Python except mid-flight values of an animation whose easing overshoots; this saturates (and maps
// nan to 0) so that case, and any value the invariant did not foresee, is defined behaviour instead of
// an undefined float -> int cast. It is a memory-safety backstop, never a substitute for the check.
static inline int satInt(double v)
{
    if (!(v == v)) return 0;
    constexpr double lim = static_cast<double>(INT_MAX / 2);
    return static_cast<int>(v > lim ? lim : (v < -lim ? -lim : v));
}

sf::Vector2f UIGridView::getEffectiveCellSize() const
{
    const sf::Vector2i cell_px = cellSize();
    return sf::Vector2f(cell_px.x * zoom, cell_px.y * zoom);
}

sf::Vector2i UIGridView::cellSize() const
{
    return renderCellSizeFor(grid_data ? grid_data->cellSize() : sf::Vector2i(1, 1));
}

// #454: the render cell size rule, in one place.
static sf::Vector2i renderCellRule(const std::optional<sf::Vector2i>& own_cell,
                                   const std::shared_ptr<PyTexture>& own_tex, sf::Vector2i data_cell)
{
    if (own_cell) return *own_cell;
    if (own_tex) return sf::Vector2i(own_tex->sprite_width, own_tex->sprite_height);
    return data_cell;
}

sf::Vector2i UIGridView::renderCellSizeFor(sf::Vector2i data_cell) const
{
    return renderCellRule(view_cell_size, view_texture, data_cell);
}

std::shared_ptr<PyTexture> UIGridView::inheritedTexture() const
{
    if (view_texture) return view_texture;
    return grid_data ? grid_data->getTexture() : nullptr;
}

bool UIGridView::warnTextureConflict()
{
    auto data_tex = grid_data ? grid_data->getTexture() : nullptr;
    if (!view_texture || !data_tex || view_texture == data_tex) return true;
    if (warned_view_tex.lock() == view_texture && warned_data_tex.lock() == data_tex) return true;
    warned_view_tex = view_texture;
    warned_data_tex = data_tex;
    const PyTexture& v = *view_texture;
    const PyTexture& d = *data_tex;
    const bool same_size = v.sprite_width == d.sprite_width && v.sprite_height == d.sprite_height;
    // A generated texture's name ("<...>") is not a file: two of them are not "loaded twice".
    const bool same_file = v.getSource() == d.getSource() && !v.getSource().empty() && v.getSource()[0] != '<';
    std::ostringstream msg;
    if (same_file && same_size) {
        // case A
        msg << "this GridView's view_texture and its GridData's texture are two Texture objects "
               "loaded from the same file ('" << v.getSource() << "', " << v.sprite_width << "x"
            << v.sprite_height << "): the texture is loaded twice. Share one Texture object "
               "(view.view_texture = data.texture), or set view_texture = None to inherit it.";
    } else {
        // case B
        msg << "this GridView's view_texture ('" << v.getSource() << "', " << v.sprite_width << "x"
            << v.sprite_height << ") overrides its GridData's texture ('" << d.getSource() << "'";
        if (!same_size) msg << ", " << d.sprite_width << "x" << d.sprite_height;
        msg << ") for everything here with no texture of its own";
        if (!same_size) msg << ", and the view draws " << v.sprite_width << "x" << v.sprite_height
                            << " cells unless view_cell_size is set";
        msg << ". If that is intended, filter mcrfpy.TextureWarning.";
    }
    return PyErr_WarnEx(McRFPy_API::texture_warning, msg.str().c_str(), 1) == 0;
}

void UIGridView::applyDefaultCamera()
{
    // Cell (0, 0) at the top left, as at construction (#169). Depends on zoom (#530).
    center_x = box.getSize().x / (2.0f * zoom);
    center_y = box.getSize().y / (2.0f * zoom);
}

static bool parse_view_cell_size(PyObject* value, std::optional<sf::Vector2i>& out);  // #454

enum class CameraFree { Zoom, Width, Height, Size, Centre };
static void capCamera(CameraFree free, float& zoom, float& w, float& h, float& cx, float& cy);

void UIGridView::onCellSizeChanged(sf::Vector2i old, sf::Vector2i now)
{
    // A view sized to show the whole map (the default) keeps showing it.
    if (size_follows_map && grid_data) {
        applySize(grid_data->grid_w * (float)now.x, grid_data->grid_h * (float)now.y);
        ensureRenderTextureSize();
    }
    if (!camera_is_default) {
        // The camera is in the view's (render) pixels: keep the same cells centered.
        center_x = center_x / old.x * now.x;
        center_y = center_y / old.y * now.y;
    }
    // The Python setters checked this change (checkCellSize) and it is a no-op for them. The first
    // draw of a texture-less grid assigns the default texture and cannot raise: the camera is capped
    // to the nearest valid one (#558).
    {
        float w = box.getSize().x, h = box.getSize().y;
        capCamera(CameraFree::Zoom, zoom, w, h, center_x, center_y);
    }
    if (camera_is_default) applyDefaultCamera();
    markDirty();
}

sf::Vector2f UIGridView::localToGridWorld(sf::Vector2f local) const
{
    // Exact inverse of render()'s rasterize-then-composite transform (including
    // the int truncation of left/top_spritepixels), so hit testing matches what
    // is drawn -- rotated camera included.
    //
    // render(): grid-world -> texture pixel
    //     T = (gw - spritepixels) * zoom          [texture is aabb_w x aabb_h]
    // then the texture is blitted rotated by camera_rotation about its center,
    // landing on the widget center:
    //     L - box_center = R(camera_rotation) * (T - tex_center)
    // Inverting: T = R(-camera_rotation) * (L - box_center) + tex_center,
    //            gw = T / zoom + spritepixels.
    const float grid_w_px = box.getSize().x;
    const float grid_h_px = box.getSize().y;

    const float rad = camera_rotation * (float)(M_PI / 180.0);
    const float cos_r = std::cos(rad);
    const float sin_r = std::sin(rad);
    // Same AABB the renderer rasterizes into (equals the box when unrotated).
    const float aabb_w = grid_w_px * std::abs(cos_r) + grid_h_px * std::abs(sin_r);
    const float aabb_h = grid_w_px * std::abs(sin_r) + grid_h_px * std::abs(cos_r);

    const float dx = local.x - grid_w_px / 2.0f;
    const float dy = local.y - grid_h_px / 2.0f;
    // R(-camera_rotation) applied to (dx, dy), then re-centered on the AABB.
    const float tx =  dx * cos_r + dy * sin_r + aabb_w / 2.0f;
    const float ty = -dx * sin_r + dy * cos_r + aabb_h / 2.0f;

    int left_spritepixels = satInt(center_x - (aabb_w / 2.0 / zoom));
    int top_spritepixels  = satInt(center_y - (aabb_h / 2.0 / zoom));
    return sf::Vector2f(tx / zoom + left_spritepixels,
                        ty / zoom + top_spritepixels);
}

std::optional<sf::Vector2i> UIGridView::cellAtLocal(sf::Vector2f local) const
{
    if (!grid_data) return std::nullopt;
    if (local.x < 0 || local.y < 0 ||
        local.x >= box.getSize().x || local.y >= box.getSize().y) {
        return std::nullopt;
    }
    const sf::Vector2i cell_px = cellSize();
    int cw = cell_px.x;
    int ch = cell_px.y;
    sf::Vector2f gw = localToGridWorld(local);
    int cx = satInt(std::floor(gw.x / cw));
    int cy = satInt(std::floor(gw.y / ch));
    if (cx < 0 || cx >= grid_data->grid_w || cy < 0 || cy >= grid_data->grid_h)
        return std::nullopt;
    return sf::Vector2i(cx, cy);
}

void UIGridView::center_camera()
{
    if (!grid_data) return;
    const sf::Vector2i cell_px = cellSize();
    int cw = cell_px.x;
    int ch = cell_px.y;
    center_x = (grid_data->grid_w / 2.0f) * cw;
    center_y = (grid_data->grid_h / 2.0f) * ch;
    camera_is_default = false;
}

void UIGridView::center_camera(float tile_x, float tile_y)
{
    const sf::Vector2i cell_px = cellSize();
    int cw = cell_px.x;
    int ch = cell_px.y;
    center_x = tile_x * cw;
    center_y = tile_y * ch;
    camera_is_default = false;
}

// =========================================================================
// Render -- adapted from PyGridData::render()
// =========================================================================
void UIGridView::render(sf::Vector2f offset, sf::RenderTarget& target)
{
    if (!visible || !grid_data) return;

    // #453: drawn with no texture anywhere in the lookup order (#454: the view's, the data's)
    // -- assign mcrfpy.default_texture to the DATA (with a TextureWarning). This can change the
    // cell size, so it comes before anything that reads it.
    if (!view_texture && !grid_data->ensureTextureForDrawing()) {
        mcrf::print_callback_exception();  // the TextureWarning goes through user warnings hooks
        return;
    }
    // #454: a view_texture that differs from the data's warns, once per pair.
    if (!warnTextureConflict()) {
        mcrf::print_callback_exception();
        return;
    }

    ensureRenderTextureSize();

    // #351 - clean-state early-out: re-blit the cached RenderTexture when nothing
    // affecting the raster changed since last frame. Camera params are compared
    // directly (view-local); grid content changes bump content_generation. The
    // perspective overlay (single source of truth: this view's own
    // perspective_enabled, see #355 fix) and any grid children are conservative
    // always-render carve-outs until tracked precisely (#352).
    // last_perspective_enabled: the cached raster HAS an overlay baked into it, so
    // the frame that turns perspective off must re-rasterize even though every
    // other input is unchanged (otherwise the fog stays on screen forever).
    bool can_skip =
        has_rendered_once
        // #364 - a child mutation (move, recolor, add, remove) reaches us as
        // render_dirty via the parent chain, because grid children now parent to the
        // view. The children carve-out below cannot catch the removal of the LAST
        // child -- children is empty by then, so the carve-out lifts and the cached
        // raster, which still has that child baked into it, would be re-blitted.
        && !render_dirty
        && !perspective_enabled
        && !last_perspective_enabled
        && (!children || children->empty())
        && grid_data->content_generation == last_content_gen
        && center_x == last_center_x && center_y == last_center_y
        && zoom == last_zoom && camera_rotation == last_camera_rotation
        && box.getSize() == last_box_size
        && fill_color == last_fill_color
        && renderTextureSize == last_render_tex_size;
    if (can_skip) {
        if (rotation != 0.0f) {
            output.setOrigin(origin);
            output.setRotation(rotation);
            output.setPosition(box.getPosition() + offset + origin);
        } else {
            output.setOrigin(0, 0);
            output.setRotation(0);
            output.setPosition(box.getPosition() + offset);
        }
        drawOutput(target);
        return;
    }

    const sf::Vector2i cell_px = cellSize();
    int cell_width = cell_px.x;
    int cell_height = cell_px.y;

    // #454: inheriting layers draw with this view's inherited texture for the rest of the draw.
    // The scope holds the GridData (user code -- a warnings hook -- can run during the draw and
    // drop this view's reference) and restores the previous value (a nested view of the same data).
    const std::shared_ptr<PyTexture> inherited = inheritedTexture();
    struct DrawingTexture {
        std::shared_ptr<GridData> d;
        std::shared_ptr<PyTexture> previous;
        DrawingTexture(std::shared_ptr<GridData> data, std::shared_ptr<PyTexture> t)
            : d(std::move(data)), previous(d->drawing_texture) { d->drawing_texture = std::move(t); }
        ~DrawingTexture() { d->drawing_texture = std::move(previous); }
    } drawing_texture_scope(grid_data, inherited);

    bool has_camera_rotation = (camera_rotation != 0.0f);
    float grid_w_px = box.getSize().x;
    float grid_h_px = box.getSize().y;

    float rad = camera_rotation * (M_PI / 180.0f);
    float cos_r = std::cos(rad);
    float sin_r = std::sin(rad);
    float abs_cos = std::abs(cos_r);
    float abs_sin = std::abs(sin_r);
    float aabb_w = grid_w_px * abs_cos + grid_h_px * abs_sin;
    float aabb_h = grid_w_px * abs_sin + grid_h_px * abs_cos;

    sf::RenderTexture* activeTexture = &renderTexture;

    // #562/#563: the whole chain is premultiplied, with or without a shader -- the textures are
    // cleared with the premultiplied fill, layers/entities/overlays draw into them with plain alpha
    // blending (which keeps a premultiplied destination premultiplied), and the result is composited
    // with kPremultipliedBlend (drawOutput). A shader samples it premultiplied and returns
    // premultiplied colour.
    const sf::Color clear_fill = sf::Color(
        static_cast<sf::Uint8>(fill_color.r * fill_color.a / 255.0f + 0.5f),
        static_cast<sf::Uint8>(fill_color.g * fill_color.a / 255.0f + 0.5f),
        static_cast<sf::Uint8>(fill_color.b * fill_color.a / 255.0f + 0.5f),
        fill_color.a);

    if (has_camera_rotation) {
        unsigned int needed_size = static_cast<unsigned int>(std::max(aabb_w, aabb_h) + 1);
        if (!rotationTexture) rotationTexture = std::make_unique<sf::RenderTexture>();  // #338
        if (rotationTextureSize < needed_size) {
            rotationTexture->create(needed_size, needed_size);
            rotationTextureSize = needed_size;
        }
        activeTexture = rotationTexture.get();
        activeTexture->clear(clear_fill);
    } else {
        output.setPosition(box.getPosition() + offset);
        output.setTextureRect(sf::IntRect(0, 0, grid_w_px, grid_h_px));
        renderTexture.clear(clear_fill);
    }

    float render_w = has_camera_rotation ? aabb_w : grid_w_px;
    float render_h = has_camera_rotation ? aabb_h : grid_h_px;

    float center_x_sq = center_x / cell_width;
    float center_y_sq = center_y / cell_height;
    float width_sq = render_w / (cell_width * zoom);
    float height_sq = render_h / (cell_height * zoom);
    float left_edge = center_x_sq - (width_sq / 2.0);
    float top_edge = center_y_sq - (height_sq / 2.0);
    int left_spritepixels = satInt(center_x - (render_w / 2.0 / zoom));
    int top_spritepixels = satInt(center_y - (render_h / 2.0 / zoom));
    int x_limit = satInt(static_cast<double>(left_edge) + width_sq + 2);
    if (x_limit > grid_data->grid_w) x_limit = grid_data->grid_w;
    int y_limit = satInt(static_cast<double>(top_edge) + height_sq + 2);
    if (y_limit > grid_data->grid_h) y_limit = grid_data->grid_h;

    // #341: re-instrument the grid render counters. These were declared and reset
    // every frame but never incremented anywhere -- the increments were lost in the
    // GridView/chunk refactor, so grid_cells_rendered/entities_rendered/
    // grid_render_time have read 0 ever since. Accumulating (not assigning) so that
    // two views over one map sum rather than clobber each other.
    auto& metrics = Resources::game->metrics;
    ScopedAccumTimer gridTimer(metrics.gridRenderTime);

    // Cells actually inside the viewport window, per layer drawn.
    const int x_start = std::max(0, satInt(left_edge));
    const int y_start = std::max(0, satInt(top_edge));
    const int visible_cells = std::max(0, x_limit - x_start) * std::max(0, y_limit - y_start);

    // Render layers below entities (z_index <= 0)
    grid_data->sortLayers();
    int layers_drawn = 0;
    for (auto& layer : grid_data->layers) {
        if (layer->z_index > 0) break;  // #257: z_index=0 is ground level (below entities)
        layer->render(*activeTexture, left_spritepixels, top_spritepixels,
                     satInt(left_edge), satInt(top_edge), x_limit, y_limit, zoom, cell_width, cell_height);
        ++layers_drawn;
    }

    // Render entities
    if (grid_data->entities) {
        ScopedAccumTimer entityTimer(metrics.entityRenderTime);
        // #480: entities stretch by the grid texture's fit, even one with its own texture,
        // so sprites keep their size relative to the grid's (a 16x24 hero on 16x16 cells
        // stays 1.5 cells tall). No grid texture: nothing to stretch against, factor 1.
        // #454: the grid texture here is the view's inherited one (view_texture, else the data's).
        const sf::Vector2f stretch = inherited ? inherited->cellFit(cell_width, cell_height)
                                               : sf::Vector2f(1.0f, 1.0f);
        metrics.totalEntities += static_cast<int>(grid_data->entities->size());
        for (auto& e : *grid_data->entities) {
            if (e->position.x < left_edge - 2 || e->position.x >= left_edge + width_sq + 2 ||
                e->position.y < top_edge - 2 || e->position.y >= top_edge + height_sq + 2) {
                continue;
            }
            auto& drawent = e->sprite;
            drawent.setScale(stretch * zoom);
            // sprite_offset is in texture pixels, so it stretches with the sprite.
            auto pixel_pos = sf::Vector2f(
                (e->position.x*cell_width - left_spritepixels + e->sprite_offset.x * stretch.x) * zoom,
                (e->position.y*cell_height - top_spritepixels + e->sprite_offset.y * stretch.y) * zoom);
            // #454: an entity with no texture of its own draws with the view's inherited one.
            drawent.render(pixel_pos, *activeTexture, inherited);
            ++metrics.entitiesRendered;
        }
    }

    // Render layers above entities (z_index > 0)
    for (auto& layer : grid_data->layers) {
        if (layer->z_index <= 0) continue;  // #257: skip ground-level and below
        layer->render(*activeTexture, left_spritepixels, top_spritepixels,
                     satInt(left_edge), satInt(top_edge), x_limit, y_limit, zoom, cell_width, cell_height);
        ++layers_drawn;
    }

    // One "cell rendered" per cell per layer drawn -- i.e. cell draw operations.
    metrics.gridCellsRendered += visible_cells * layers_drawn;

    // Children (grid-world pixel coordinates; owned by this view -- #364)
    if (children && !children->empty()) {
        if (children_need_sort) {
            std::stable_sort(children->begin(), children->end(),
                [](const auto& a, const auto& b) { return a->z_index < b->z_index; });
            children_need_sort = false;
        }
        for (auto& child : *children) {
            if (!child->visible) continue;
            float child_grid_x = child->position.x / cell_width;
            float child_grid_y = child->position.y / cell_height;
            if (child_grid_x < left_edge - 2 || child_grid_x >= left_edge + width_sq + 2 ||
                child_grid_y < top_edge - 2 || child_grid_y >= top_edge + height_sq + 2)
                continue;
            // #476: render() takes the PARENT's origin and adds the child's own
            // position, so hand it the offset that lands `position` on its pixel.
            auto pixel_pos = sf::Vector2f(
                (child->position.x - left_spritepixels) * zoom,
                (child->position.y - top_spritepixels) * zoom);
            child->render(pixel_pos - child->position, *activeTexture);
        }
    }

    // Perspective overlay (#355: state owned by the view -- see get/set_perspective)
    if (perspective_enabled) {
        // #341: accumulate -- with two perspective views on screen, assignment made
        // the second view's time silently replace the first's.
        ScopedAccumTimer fovTimer(Resources::game->metrics.fovOverlayTime);
        auto entity = perspective_entity.lock();
        sf::RectangleShape overlay;
        overlay.setSize(sf::Vector2f(cell_width * zoom, cell_height * zoom));

        if (entity && entity->perspective_map) {
            // #294: perspective_map values: 0=unknown, 1=discovered, 2=visible.
            const uint8_t* pm = entity->perspective_map->data();
            const int pm_w = entity->perspective_map->width();
            const int pm_h = entity->perspective_map->height();
            for (int x = std::max(0, satInt(static_cast<double>(left_edge) - 1)); x < x_limit; x++) {
                for (int y = std::max(0, satInt(static_cast<double>(top_edge) - 1)); y < y_limit; y++) {
                    if (x < 0 || x >= grid_data->grid_w || y < 0 || y >= grid_data->grid_h) continue;
                    if (x >= pm_w || y >= pm_h) continue;
                    auto pixel_pos = sf::Vector2f(
                        (x*cell_width - left_spritepixels) * zoom,
                        (y*cell_height - top_spritepixels) * zoom);
                    uint8_t state = pm[y * pm_w + x];
                    overlay.setPosition(pixel_pos);
                    if (state == 0) {
                        overlay.setFillColor(sf::Color(0, 0, 0, 255));
                        activeTexture->draw(overlay);
                    } else if (state == 1) {
                        overlay.setFillColor(sf::Color(32, 32, 40, 192));
                        activeTexture->draw(overlay);
                    }
                    // state == 2: visible -- no overlay
                }
            }
        } else {
            for (int x = std::max(0, satInt(static_cast<double>(left_edge) - 1)); x < x_limit; x++) {
                for (int y = std::max(0, satInt(static_cast<double>(top_edge) - 1)); y < y_limit; y++) {
                    if (x < 0 || x >= grid_data->grid_w || y < 0 || y >= grid_data->grid_h) continue;
                    auto pixel_pos = sf::Vector2f(
                        (x*cell_width - left_spritepixels) * zoom,
                        (y*cell_height - top_spritepixels) * zoom);
                    overlay.setPosition(pixel_pos);
                    overlay.setFillColor(sf::Color(0, 0, 0, 255));
                    activeTexture->draw(overlay);
                }
            }
        }
    }

    activeTexture->display();

    // Camera rotation compositing
    if (has_camera_rotation) {
        // #562: the fill is already in the rotated texture; do not lay it down a second time.
        renderTexture.clear(sf::Color::Transparent);
        sf::Sprite rotatedSprite(rotationTexture->getTexture());
        float tex_center_x = aabb_w / 2.0f;
        float tex_center_y = aabb_h / 2.0f;
        rotatedSprite.setOrigin(tex_center_x, tex_center_y);
        rotatedSprite.setRotation(camera_rotation);
        rotatedSprite.setPosition(grid_w_px / 2.0f, grid_h_px / 2.0f);
        rotatedSprite.setTextureRect(sf::IntRect(0, 0, satInt(aabb_w), satInt(aabb_h)));
        renderTexture.draw(rotatedSprite, kPremultipliedBlend);
        renderTexture.display();
        output.setPosition(box.getPosition() + offset);
        output.setTextureRect(sf::IntRect(0, 0, grid_w_px, grid_h_px));
    }

    if (rotation != 0.0f) {
        output.setOrigin(origin);
        output.setRotation(rotation);
        output.setPosition(box.getPosition() + offset + origin);
    } else {
        output.setOrigin(0, 0);
        output.setRotation(0);
    }

    // #351 - record the inputs this raster was built from for next frame's early-out.
    has_rendered_once = true;
    // #364 - the raster is now current with every child mutation that pushed dirt up
    // the parent chain into us. Clearing here is what makes render_dirty a usable
    // early-out input (see can_skip): without it the flag latches true forever after
    // the first child edit and the early-out could never fire again.
    clearDirty();
    last_content_gen = grid_data->content_generation;
    last_center_x = center_x;
    last_center_y = center_y;
    last_zoom = zoom;
    last_camera_rotation = camera_rotation;
    last_box_size = box.getSize();
    last_fill_color = fill_color;
    last_render_tex_size = renderTextureSize;
    last_perspective_enabled = perspective_enabled;

    drawOutput(target);
}

// #563: composite the premultiplied raster once, at the view's opacity -- colour and alpha alike,
// which a shader receives as gl_Color = (o, o, o, o). (Before #563 a view's opacity was never
// applied: the output sprite was always drawn at full opacity.)
void UIGridView::drawOutput(sf::RenderTarget& target)
{
    const auto o = static_cast<sf::Uint8>(255 * opacity);
    output.setColor(sf::Color(o, o, o, o));
    if (shader && shader->shader) {
        sf::Vector2f resolution(box.getSize().x, box.getSize().y);
        PyShader::applyEngineUniforms(*shader->shader, resolution);
        if (uniforms) uniforms->applyTo(*shader->shader);
        sf::RenderStates states(shader->shader.get());
        states.blendMode = kPremultipliedBlend;
        target.draw(output, states);
    } else {
        target.draw(output, kPremultipliedBlend);
    }
}

UIDrawable* UIGridView::click_at(sf::Vector2f point)
{
    // point is in PARENT-LOCAL space (UIFrame::click_at passes point - position down).
    if (!box.getGlobalBounds().contains(point)) return nullptr;
    if (!grid_data) {
        // #365: a view with no cells cannot produce a cell event. Drop any cell
        // stashed by an earlier click, or dispatchCellClick would fire it for a
        // grid that no longer exists.
        last_clicked_cell = std::nullopt;
        return (click_callable || is_python_subclass) ? this : nullptr;
    }

    sf::Vector2f local = point - box.getPosition();
    sf::Vector2f gw    = localToGridWorld(local);

    const sf::Vector2i cell_px = cellSize();
    int cw = cell_px.x;
    int ch = cell_px.y;
    float grid_x = gw.x / cw;
    float grid_y = gw.y / ch;

    // 1. Children first (drawn on top). Children of a grid live in GRID-WORLD PIXEL
    //    coordinates -- NOT view-local, NOT screen (#360, by design: moving the
    //    camera must not move a child's logical position). Do not "fix" this.
    if (children && !children->empty()) {
        if (children_need_sort) {
            std::stable_sort(children->begin(), children->end(),
                [](const auto& a, const auto& b) { return a->z_index < b->z_index; });
            children_need_sort = false;
        }
        for (auto it = children->rbegin(); it != children->rend(); ++it) {
            auto& child = *it;
            if (!child->visible) continue;
            if (auto target = child->click_at(gw)) return target;
        }
    }

    // 2. Entities: 1x1 cell hit box matching the renderer, which draws the sprite at
    //    position.x * cell_width -- i.e. cell [pos, pos+1).
    //    NOTE: unreachable from Python today -- Entity exposes no on_click/sprite
    //    binding, so entity->sprite.click_callable can never be set, and this branch
    //    cannot fire. Implemented per #355; dead until an Entity.on_click binding
    //    exists (needs its own issue).
    if (grid_data->entities) {
        for (auto it = grid_data->entities->rbegin(); it != grid_data->entities->rend(); ++it) {
            auto& entity = *it;
            if (!entity || !entity->sprite.visible) continue;
            float dx = grid_x - entity->position.x;
            float dy = grid_y - entity->position.y;
            if (dx >= 0.0f && dx < 1.0f && dy >= 0.0f && dy < 1.0f) {
                if (entity->sprite.click_callable) return &entity->sprite;
            }
        }
    }

    // 3. The cell itself. Stash for dispatchCellClick (PyScene has only global coords).
    //    #365: only stash when we are actually returning ourselves as the click
    //    target. Returning nullptr means PyScene never calls dispatchCellClick, so
    //    nothing would consume the stash (dispatchCellClick clears it on read) and
    //    the cell would linger until some later dispatch fired it.
    if (click_callable || is_python_subclass || on_cell_click_callable) {
        last_clicked_cell = cellAtLocal(local);
        return this;
    }
    last_clicked_cell = std::nullopt;
    return nullptr;
}

// Property system. The shared names (x, y, pos, w, h, size, rotation, origin,
// opacity, z_index) are handled by UIDrawable (#426, lost in the #355 type split).
// ============================================================================
// The camera invariant (#558). ONE rule, checked wherever zoom, the view size, the camera centre or the
// cell size changes; a change that would violate it raises ValueError.
//
// render() and localToGridWorld() cast to int (the arithmetic is float / double, the casts are not):
//     left_spritepixels = (int)(center_x - span / (2 * zoom))          [render() and localToGridWorld()]
//     x_limit           = (int)(center_x / cell + span / (cell * zoom) + 2),   (int)left_edge, ...
// where `span` is the rasterised extent (the box, or its rotated AABB: at most |w| + |h|) and the cell
// size is >= 1. Every one of those fits an int when
//     |center_x|, |center_y| <= L      and      span / zoom <= L              (L = INT_MAX / 4)
// because then |center| + span / (2 zoom) <= 1.5 L and |center| / cell + span / (cell zoom) + 2 <=
// 2 L + 2, both below INT_MAX. The default camera centre, size / (2 zoom), is covered by span / zoom <= L.
// So the minimum zoom for a view is   max(|w| + |h|, 1) / L   (a view is at least one pixel in the
// arithmetic: a (0, 0) view does not make a tiny zoom acceptable) and the largest camera centre is L.
// ============================================================================
static constexpr double kCameraLimit = static_cast<double>(INT_MAX) / 4.0;

static bool cameraOk(double zoom, double w, double h, double cx, double cy)
{
    if (!std::isfinite(zoom) || !(zoom > 0.0)) {
        mcrf::raise_got(PyExc_ValueError, "zoom must be greater than 0", zoom);
        return false;
    }
    const double span = std::max(std::fabs(w) + std::fabs(h), 1.0);
    if (!(span / zoom <= kCameraLimit)) {
        char buf[300];
        snprintf(buf, sizeof buf,
                 "zoom %g is too small for a view of size (%g, %g): size / zoom must stay below %d data pixels "
                 "(the minimum zoom for this size is %g)",
                 zoom, w, h, (int)kCameraLimit, span / kCameraLimit);
        PyErr_SetString(PyExc_ValueError, buf);
        return false;
    }
    if (!(std::fabs(cx) <= kCameraLimit) || !(std::fabs(cy) <= kCameraLimit)) {
        char buf[200];
        snprintf(buf, sizeof buf, "camera center (%g, %g) must stay within +/-%d data pixels",
                 cx, cy, (int)kCameraLimit);
        PyErr_SetString(PyExc_ValueError, buf);
        return false;
    }
    return true;
}

// The same invariant for the two paths that cannot raise (#558): an animation tick, and the cell size
// change of a first draw with no texture. Instead of refusing, this moves the one value that is free to
// move to the nearest one cameraOk accepts (same L, same span, same arithmetic, so the two cannot
// drift): an overshooting easing displays the limit for the ticks that pass it and rejoins its curve
// when it comes back in range. Values already inside the invariant are returned untouched. Python
// setters never come through here; they call cameraOk and raise.
// float results are rounded toward the valid side: the nearest float to a limit can lie outside it.
static float floatUp(double v)
{
    float f = static_cast<float>(v);
    if (static_cast<double>(f) < v) f = std::nextafter(f, std::numeric_limits<float>::infinity());
    return f;
}
static float floatTowardZero(double v)
{
    float f = static_cast<float>(v);
    if (std::fabs(static_cast<double>(f)) > std::fabs(v)) f = std::nextafter(f, 0.0f);
    return f;
}
static float capMagnitude(float v, double limit)
{
    // nan is not within any limit; it maps to the limit's sign like an overshoot would
    if (std::fabs(static_cast<double>(v)) <= limit) return v;
    return floatTowardZero(std::copysign(limit, static_cast<double>(v)));
}

static void capCamera(CameraFree free, float& zoom, float& w, float& h, float& cx, float& cy)
{
    const double span = std::max(std::fabs(static_cast<double>(w)) + std::fabs(static_cast<double>(h)), 1.0);
    switch (free) {
    case CameraFree::Zoom: {
        const double min_zoom = span / kCameraLimit;
        if (!(zoom >= min_zoom)) zoom = floatUp(min_zoom);   // also nan, 0 and negatives
        break;
    }
    case CameraFree::Width:
    case CameraFree::Height:
    case CameraFree::Size: {
        const double max_span = static_cast<double>(zoom) * kCameraLimit;
        if (span > max_span) {
            const double aw = std::fabs(static_cast<double>(w)), ah = std::fabs(static_cast<double>(h));
            if (free == CameraFree::Width)       w = capMagnitude(w, std::max(max_span - ah, 0.0));
            else if (free == CameraFree::Height) h = capMagnitude(h, std::max(max_span - aw, 0.0));
            else {
                const double k = max_span / span;
                w = floatTowardZero(w * k);
                h = floatTowardZero(h * k);
            }
        }
        break;
    }
    case CameraFree::Centre:
        break;
    }
    cx = capMagnitude(cx, kCameraLimit);
    cy = capMagnitude(cy, kCameraLimit);
}

// The camera centre a (zoom, size) pair would have: the default camera derives it from both.
static void effectiveCenter(const UIGridView& v, double zoom, double w, double h, double& cx, double& cy)
{
    if (v.camera_is_default) {
        cx = w / (2.0 * zoom);
        cy = h / (2.0 * zoom);
    } else {
        cx = v.center_x;
        cy = v.center_y;
    }
}

bool UIGridView::checkCellSize(sf::Vector2i old, sf::Vector2i now) const
{
    // What onCellSizeChanged() would do: a view sized to the map follows it, a default camera
    // re-centres on the new size, any other camera scales its centre by now / old.
    double w = box.getSize().x, h = box.getSize().y;
    if (size_follows_map && grid_data) {
        w = grid_data->grid_w * static_cast<double>(now.x);
        h = grid_data->grid_h * static_cast<double>(now.y);
    }
    double cx, cy;
    if (camera_is_default) {
        effectiveCenter(*this, zoom, w, h, cx, cy);
    } else {
        cx = center_x / old.x * now.x;
        cy = center_y / old.y * now.y;
    }
    return cameraOk(zoom, w, h, cx, cy);
}

bool UIGridView::checkSize(sf::Vector2f s) const
{
    double cx, cy;
    effectiveCenter(*this, zoom, s.x, s.y, cx, cy);
    return cameraOk(zoom, s.x, s.y, cx, cy);
}

bool UIGridView::checkFloatTarget(const std::string& name, float final_value) const
{
    // The value an animation ENDS at must satisfy the invariant (a delta animation's end is added
    // before this is called), so the animation is refused up front. Mid-flight values of an easing that
    // overshoots (back, elastic) cannot be refused: setProperty caps them with capCamera (#558).
    const double w = box.getSize().x, h = box.getSize().y;
    double cx, cy;
    if (name == "zoom") {
        effectiveCenter(*this, final_value, w, h, cx, cy);
        return cameraOk(final_value, w, h, cx, cy);
    }
    if (name == "w") {
        effectiveCenter(*this, zoom, final_value, h, cx, cy);
        return cameraOk(zoom, final_value, h, cx, cy);
    }
    if (name == "h") {
        effectiveCenter(*this, zoom, w, final_value, cx, cy);
        return cameraOk(zoom, w, final_value, cx, cy);
    }
    if (name == "center_x") return cameraOk(zoom, w, h, final_value, camera_is_default ? w / (2.0 * zoom) : center_y);
    if (name == "center_y") return cameraOk(zoom, w, h, camera_is_default ? h / (2.0 * zoom) : center_x, final_value);
    return true;
}

bool UIGridView::checkVec2Target(const std::string& name, const sf::Vector2f& final_value) const
{
    if (name == "size") return checkSize(final_value);
    if (name == "center") return cameraOk(zoom, box.getSize().x, box.getSize().y, final_value.x, final_value.y);
    return true;
}

bool UIGridView::setProperty(const std::string& name, float value)
{
    // Each camera change marks the view dirty: a cache_subtree ancestor only redraws when told.
    // The animation path cannot raise: an out-of-range value is capped (capCamera, #558).
    if (name == "center_x" || name == "center_y") {
        float w = box.getSize().x, h = box.getSize().y;
        float cx = name == "center_x" ? value : center_x;
        float cy = name == "center_y" ? value : center_y;
        capCamera(CameraFree::Centre, zoom, w, h, cx, cy);
        center_x = cx; center_y = cy;
        camera_is_default = false; markDirty(); return true;
    }
    if (name == "zoom") {
        float w = box.getSize().x, h = box.getSize().y, cx = center_x, cy = center_y;
        zoom = value;
        capCamera(CameraFree::Zoom, zoom, w, h, cx, cy);
        if (camera_is_default) applyDefaultCamera();
        markDirty(); return true;
    }
    if (name == "w" || name == "h") {
        float w = name == "w" ? value : box.getSize().x;
        float h = name == "h" ? value : box.getSize().y;
        float cx = center_x, cy = center_y;
        capCamera(name == "w" ? CameraFree::Width : CameraFree::Height, zoom, w, h, cx, cy);
        return UIDrawable::setProperty(name, name == "w" ? w : h);
    }
    if (name == "camera_rotation") { camera_rotation = value; markDirty(); return true; }
    if (setShaderProperty(name, value)) return true;
    return UIDrawable::setProperty(name, value);
}

bool UIGridView::setProperty(const std::string& name, const sf::Vector2f& value)
{
    if (name == "center") {
        float w = box.getSize().x, h = box.getSize().y;
        float cx = value.x, cy = value.y;
        capCamera(CameraFree::Centre, zoom, w, h, cx, cy);   // #558: capped, never raised
        center_x = cx;
        center_y = cy;
        camera_is_default = false;
        markDirty();
        return true;
    }
    if (name == "size") {
        float w = value.x, h = value.y, cx = center_x, cy = center_y;
        capCamera(CameraFree::Size, zoom, w, h, cx, cy);
        return UIDrawable::setProperty(name, sf::Vector2f(w, h));
    }
    return UIDrawable::setProperty(name, value);
}

bool UIGridView::setProperty(const std::string& name, const sf::Color& value)
{
    if (name == "fill_color") { fill_color = value; markDirty(); return true; }
    return UIDrawable::setProperty(name, value);
}

bool UIGridView::getProperty(const std::string& name, float& value) const
{
    if (name == "center_x") { value = center_x; return true; }
    if (name == "center_y") { value = center_y; return true; }
    if (name == "zoom") { value = zoom; return true; }
    if (name == "camera_rotation") { value = camera_rotation; return true; }
    if (getShaderProperty(name, value)) return true;
    return UIDrawable::getProperty(name, value);
}

bool UIGridView::getProperty(const std::string& name, sf::Vector2f& value) const
{
    if (name == "center") {
        value = sf::Vector2f(center_x, center_y);
        return true;
    }
    return UIDrawable::getProperty(name, value);
}

bool UIGridView::getProperty(const std::string& name, sf::Color& value) const
{
    if (name == "fill_color") { value = fill_color; return true; }
    return UIDrawable::getProperty(name, value);
}

bool UIGridView::hasProperty(const std::string& name) const
{
    if (name == "center_x" || name == "center_y" || name == "zoom" || name == "camera_rotation" ||
        name == "center" || name == "fill_color")
        return true;
    // #106: Shader uniform properties
    if (hasShaderProperty(name))
        return true;
    return UIDrawable::hasProperty(name);
}

// =========================================================================
// Python API
// =========================================================================

// #252: Grid/GridView API Unification
// Two construction modes:
//   Mode 1 (view): Grid(grid=existing_grid, pos=..., size=...)
//   Mode 2 (factory): Grid(grid_size=..., pos=..., texture=..., ...)
//
// Mode 2 creates a UIGrid internally and copies rendering state to GridView.
// Attribute access delegates to the underlying UIGrid for data operations.

int UIGridView::init(PyUIGridViewObject* self, PyObject* args, PyObject* kwds)
{
    // #361: ONE parse for both construction modes.
    //
    //   Grid(grid_size=(80,40), pos=..., size=...)   -- creates its own GridData
    //   Grid(grid=data, pos=..., size=...)           -- a camera onto existing data
    //
    // This used to be two functions, and the factory mode built a throwaway
    // Python _GridData object just to steal its GridData base subobject via an
    // aliasing shared_ptr, then copied a dozen fields of rendering state out of
    // the discarded wrapper. The view now constructs the GridData directly. As a
    // side effect the view-mode kwarg set is no longer a crippled subset: z_index,
    // visible, opacity, on_click and align work on a second view too, which they
    // silently did not before (they raised TypeError).
    PyObject* pos_obj = nullptr;
    PyObject* size_obj = nullptr;
    PyObject* grid_size_obj = nullptr;
    PyObject* texture_obj = nullptr;
    PyObject* grid_obj = nullptr;
    PyObject* fill_color_obj = nullptr;
    PyObject* click_handler = nullptr;
    PyObject* layers_obj = nullptr;
    PyObject* parent_obj = nullptr;
    PyObject* align_obj = nullptr;
    // #169 - NaN sentinel: distinguishes "user passed a center" from "default it".
    double center_x = std::numeric_limits<double>::quiet_NaN();
    double center_y = std::numeric_limits<double>::quiet_NaN();
    double zoom = 1.0f;
    int visible = 1;
    double opacity = 1.0f;
    int z_index = 0;
    const char* name = nullptr;
    double x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    int grid_w = 2, grid_h = 2;
    double margin = 0.0f, horiz_margin = -1.0f, vert_margin = -1.0f;

    static const char* kwlist[] = {
        "pos", "size", "grid_size", "texture",   // positional
        "grid", "fill_color", "on_click", "center_x", "center_y", "zoom",
        "visible", "opacity", "z_index", "name", "x", "y", "w", "h",
        "grid_w", "grid_h", "layers", "parent",
        "align", "margin", "horiz_margin", "vert_margin",
        "view_texture", "view_cell_size",   // #454
        nullptr
    };
    PyObject* view_texture_obj = nullptr;
    PyObject* view_cell_size_obj = nullptr;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OOOOOOOdddidizddddiiOOOdddOO",
                                     const_cast<char**>(kwlist),
                                     &pos_obj, &size_obj, &grid_size_obj, &texture_obj,
                                     &grid_obj, &fill_color_obj, &click_handler,
                                     &center_x, &center_y, &zoom,
                                     &visible, &opacity, &z_index, &name,
                                     &x, &y, &w, &h, &grid_w, &grid_h,
                                     &layers_obj, &parent_obj,
                                     &align_obj, &margin, &horiz_margin, &vert_margin,
                                     &view_texture_obj, &view_cell_size_obj)) {
        return -1;
    }
    // #454: the view's own texture / cell size, parsed first (the default size uses them)
    std::shared_ptr<PyTexture> view_texture;
    if (view_texture_obj && view_texture_obj != Py_None) {
        if (!PyObject_TypeCheck(view_texture_obj, &mcrfpydef::PyTextureType) ||
            !((PyTextureObject*)view_texture_obj)->data) {
            PyErr_SetString(PyExc_TypeError, "view_texture must be a mcrfpy.Texture or None");
            return -1;
        }
        view_texture = ((PyTextureObject*)view_texture_obj)->data;
    }
    std::optional<sf::Vector2i> view_cell_size;
    if (view_cell_size_obj && !parse_view_cell_size(view_cell_size_obj, view_cell_size)) return -1;

    const bool attaching = (grid_obj && grid_obj != Py_None);

    // --------------------------------------------------------------------
    // The map: attach to an existing one, or build a new one.
    // --------------------------------------------------------------------
    if (attaching) {
        // A camera onto someone else's map cannot also specify that map's shape.
        // Silently ignoring these would quietly hand back a view of a DIFFERENT
        // size than asked for.
        if (grid_size_obj || texture_obj || layers_obj) {
            PyErr_SetString(PyExc_TypeError,
                "grid= names an existing GridData; grid_size/texture/layers describe a "
                "new one. Pass one or the other, not both.");
            return -1;
        }

        if (PyObject_TypeCheck(grid_obj, &mcrfpydef::PyGridDataType)) {
            self->data->grid_data = ((PyGridDataObject*)grid_obj)->data;
        } else if (PyObject_TypeCheck(grid_obj, &mcrfpydef::PyUIGridViewType)) {
            // Another Grid/GridView: share the map it is looking at.
            self->data->grid_data = ((PyUIGridViewObject*)grid_obj)->data->grid_data;
        } else {
            PyErr_SetString(PyExc_TypeError, "grid must be a GridData or a Grid");
            return -1;
        }
        if (!self->data->grid_data) {
            PyErr_SetString(PyExc_ValueError, "grid has no data to view");
            return -1;
        }
    } else {
        std::shared_ptr<PyTexture> texture;
        if (PyGridData::parse_grid_shape(grid_size_obj, texture_obj,
                                         grid_w, grid_h, texture) < 0) {
            return -1;
        }
        self->data->grid_data = std::make_shared<GridData>(grid_w, grid_h, texture);
        if (PyGridData::apply_layers_arg(self->data->grid_data, layers_obj) < 0) {
            return -1;
        }
    }

    // #558: a COPY (shared ownership), not a reference to the member: the colour / position / size
    // conversions below run user code that can set view.grid_data = None. The view is bound to THIS
    // map again just before it is registered.
    const std::shared_ptr<GridData> grid_data = self->data->grid_data;

    // --------------------------------------------------------------------
    // The camera: this view's own rendering state.
    // --------------------------------------------------------------------
    // pos / size: the checked converter (nan/inf and out-of-range are errors, #540 item 12).
    if (pos_obj && pos_obj != Py_None) {
        sf::Vector2f p;
        if (!mcrf::to_vector2f(pos_obj, p, "pos")) return -1;
        x = p.x;
        y = p.y;
    }

    bool size_follows_map = false;
    if (size_obj && size_obj != Py_None) {
        sf::Vector2f s;
        if (!mcrf::to_vector2f(size_obj, s, "size")) return -1;
        w = s.x;
        h = s.y;
    } else if (w == 0.0f && h == 0.0f) {
        // Default: show the whole map at 1:1, following the (render, #454) cell size (#453).
        const sf::Vector2i cell = renderCellRule(view_cell_size, view_texture, grid_data->cellSize());
        w = grid_data->grid_w * static_cast<float>(cell.x);
        h = grid_data->grid_h * static_cast<float>(cell.y);
        size_follows_map = true;
    }

    // center_x / center_y: nan is the "not given" sentinel (#169); infinity is ValueError and a
    // finite value beyond float range OverflowError, like every other constructor float.
    if ((!std::isnan(center_x) && !mcrf::require_finite(center_x, "center_x")) ||
        (!std::isnan(center_y) && !mcrf::require_finite(center_y, "center_y"))) {
        return -1;
    }
    if (!mcrf::require_finite(x, "x") || !mcrf::require_finite(y, "y") ||
        !mcrf::require_finite(w, "w") || !mcrf::require_finite(h, "h") ||
        !mcrf::require_finite(zoom, "zoom") || !mcrf::require_finite(opacity, "opacity") ||
        !mcrf::require_finite(margin, "margin") || !mcrf::require_finite(horiz_margin, "horiz_margin") ||
        !mcrf::require_finite(vert_margin, "vert_margin")) {
        return -1;
    }
    // #558: the camera invariant on the would-be values BEFORE anything is written, so a failed
    // __init__ leaves the object as it was (zoom positive AFTER narrowing to float, the span / zoom
    // bound, the centre bound). A double 1e-46 zoom is 0.0f.
    const bool camera_default = std::isnan(center_x) && std::isnan(center_y);
    if (std::isnan(center_x)) center_x = w / (2.0f * zoom);  // #169 - tile (0,0) at the widget's top-left
    if (std::isnan(center_y)) center_y = h / (2.0f * zoom);
    if (!cameraOk(static_cast<float>(zoom), static_cast<float>(w), static_cast<float>(h),
                  static_cast<float>(center_x), static_cast<float>(center_y))) return -1;

    self->data->view_texture = view_texture;
    self->data->view_cell_size = view_cell_size;
    self->data->size_follows_map = size_follows_map;
    self->data->zoom = static_cast<float>(zoom);
    self->data->position = sf::Vector2f(x, y);
    self->data->box.setPosition(self->data->position);
    self->data->box.setSize(sf::Vector2f(w, h));
    self->data->visible = visible;
    self->data->assignOpacity(opacity);  // the setter's clamp, not a raw store (#540)
    self->data->initZIndex(z_index, args, kwds, kwlist);  // #552
    if (name) self->data->UIDrawable::name = std::string(name);

    self->data->camera_is_default = camera_default;
    self->data->center_x = center_x;
    self->data->center_y = center_y;

    if (fill_color_obj && fill_color_obj != Py_None) {
        if (!PyColor::to_color(fill_color_obj, self->data->fill_color)) return -1;  // #450
    }

    if (click_handler && click_handler != Py_None) {
        if (!PyCallable_Check(click_handler)) {
            PyErr_SetString(PyExc_TypeError, "on_click must be callable");
            return -1;
        }
        self->data->click_register(click_handler);
    }

    UIDRAWABLE_PROCESS_ALIGNMENT(self->data, align_obj, margin, horiz_margin, vert_margin);

    self->data->ensureRenderTextureSize();

    // #359 - Register with the map so data-layer mutations invalidate THIS view's
    // cache and push dirt up ITS ancestor chain. Registration order matters: the
    // creating view is views.front().
    self->data->grid_data = grid_data;  // (see above)
    grid_data->registerView(self->data);

    // Never reset weakreflist here: tp_new zero-fills it, and a re-run __init__ would
    // orphan the wrapper cache's weak reference (a use-after-free, #468).

    if (mcrf::register_wrapper(self->data->serial_number, (PyObject*)self) < 0) return -1;
    self->data->is_python_subclass =
        (PyObject*)Py_TYPE(self) != (PyObject*)&mcrfpydef::PyUIGridViewType;

    if (parent_obj && parent_obj != Py_None) {
        UIDRAWABLE_ATTACH_TO_PARENT(parent_obj, self);
    }

    return 0;
}

PyObject* UIGridView::repr(PyUIGridViewObject* self)
{
    std::ostringstream ss;
    ss << "<GridView";
    if (self->data->grid_data) {
        ss << " (" << self->data->grid_data->grid_w << "x" << self->data->grid_data->grid_h << ")";
    } else {
        ss << " (no data)";
    }
    ss << " pos=(" << self->data->box.getPosition().x << ", " << self->data->box.getPosition().y << ")"
       << " size=(" << self->data->box.getSize().x << ", " << self->data->box.getSize().y << ")"
       << " zoom=" << self->data->zoom << ">";
    return PyUnicode_FromString(ss.str().c_str());
}

// =========================================================================
// #252: Attribute delegation to underlying Grid (UIGrid)
// =========================================================================

PyObject* UIGridView::get_grid_pyobj(PyUIGridViewObject* self)
{
    if (!self->data || !self->data->grid_data) {
        return nullptr;
    }
    return get_grid(self, nullptr);  // Returns new ref to internal UIGrid wrapper
}

PyObject* UIGridView::getattro(PyObject* self, PyObject* name)
{
    // First try normal attribute lookup on GridView (own getsetters + methods)
    PyObject* result = PyObject_GenericGetAttr(self, name);
    if (result) return result;

    // Only delegate on AttributeError, not other exceptions
    if (!PyErr_ExceptionMatches(PyExc_AttributeError)) return nullptr;

    PyUIGridViewObject* view = (PyUIGridViewObject*)self;
    if (!view->data || !view->data->grid_data) {
        // No grid data - can't delegate, return original AttributeError
        return nullptr;
    }

    // Clear error and try the internal Grid object
    PyErr_Clear();

    PyObject* grid = get_grid_pyobj(view);
    if (!grid) {
        PyErr_Format(PyExc_AttributeError,
            "'Grid' object has no attribute '%.200s'",
            PyUnicode_AsUTF8(name));
        return nullptr;
    }

    result = PyObject_GetAttr(grid, name);
    Py_DECREF(grid);
    return result;  // Returns result or propagates Grid's AttributeError
}

int UIGridView::setattro(PyObject* self, PyObject* name, PyObject* value)
{
    // First try normal attribute set on GridView (own getsetters)
    int result = PyObject_GenericSetAttr(self, name, value);
    if (result == 0) return 0;

    // Only delegate on AttributeError
    if (!PyErr_ExceptionMatches(PyExc_AttributeError)) return -1;

    PyUIGridViewObject* view = (PyUIGridViewObject*)self;
    if (!view->data || !view->data->grid_data) {
        return -1;  // No grid data, return original error
    }

    PyErr_Clear();

    PyObject* grid = get_grid_pyobj(view);
    if (!grid) {
        PyErr_Format(PyExc_AttributeError,
            "'Grid' object has no attribute '%.200s'",
            PyUnicode_AsUTF8(name));
        return -1;
    }

    result = PyObject_SetAttr(grid, name, value);
    Py_DECREF(grid);
    return result;
}

// Property getters/setters
PyObject* UIGridView::get_grid(PyUIGridViewObject* self, void* closure)
{
    if (!self->data->grid_data) Py_RETURN_NONE;

    // #348: fast path -- the view holds a persistent strong ref to the internal
    // Grid wrapper, so repeated access (grid.at(), grid.entities, layer writes,
    // per-cell procgen loops) reuses one object instead of allocating a fresh
    // wrapper + weakref every call (previously 0% cache-hit alloc churn).
    if (self->data->cached_grid_wrapper) {
        Py_INCREF(self->data->cached_grid_wrapper);
        return self->data->cached_grid_wrapper;
    }

    // #361: build (or find) the map's one Python wrapper, then adopt it as this
    // view's persistent cache so subsequent accesses hit the fast path above.
    // The aliasing shared_ptr this used to reconstruct -- to recover the "full
    // UIGrid" that every GridData was secretly a base subobject of -- is gone
    // along with UIGrid itself.
    PyObject* pyGrid = PyGridData::pyobject_for(self->data->grid_data);
    if (!pyGrid || pyGrid == Py_None) return pyGrid;

    // pyobject_for returns a strong ref; keep it as the view's cache and hand a
    // second ref to the caller.
    self->data->cached_grid_wrapper = pyGrid;
    Py_INCREF(pyGrid);
    return pyGrid;
}

int UIGridView::set_grid(PyUIGridViewObject* self, PyObject* value, void* closure)
{
    // #348: the persistent wrapper tracks the *current* grid_data; any reassign
    // (including to None) invalidates it so get_grid rebuilds for the new data.
    Py_CLEAR(self->data->cached_grid_wrapper);
    // #359 - Unregister self from whatever grid_data it was viewing before
    // reassignment. unregisterView matches by identity (self->data.get()), so
    // this is safe even when other views also share the old grid_data.
    if (self->data->grid_data) {
        self->data->grid_data->unregisterView(self->data.get());
    }
    if (value == Py_None) {
        self->data->grid_data = nullptr;
        return 0;
    }
    // A GridData: point this camera at that map. (#361: no aliasing cast -- the
    // wrapper holds the GridData itself, not a UIGrid it was a base subobject of.)
    if (PyObject_TypeCheck(value, &mcrfpydef::PyGridDataType)) {
        PyGridDataObject* pygrid = (PyGridDataObject*)value;
        // a local copy: dropping the old map in the assignment can run a finalizer (user code)
        // that clears grid_data again; register on what was assigned, not on the member (#558)
        const std::shared_ptr<GridData> assigned = pygrid->data;
        self->data->grid_data = assigned;
        if (assigned) assigned->registerView(self->data);
        return 0;
    }
    // A Grid/GridView: share the map it is looking at.
    if (PyObject_TypeCheck(value, &mcrfpydef::PyUIGridViewType)) {
        PyUIGridViewObject* pyview = (PyUIGridViewObject*)value;
        if (pyview->data->grid_data) {
            const std::shared_ptr<GridData> assigned = pyview->data->grid_data;
            self->data->grid_data = assigned;
            // #359: register self alongside the original owner (and any other
            // secondary views) -- does not disturb primaryView() identity,
            // which stays views.front() (the original creator).
            assigned->registerView(self->data);
            return 0;
        }
        self->data->grid_data = nullptr;
        return 0;
    }
    PyErr_SetString(PyExc_TypeError, "grid_data must be a GridData, a Grid, or None");
    return -1;
}

PyObject* UIGridView::get_center(PyUIGridViewObject* self, void* closure)
{
    return sfVector2f_to_PyObject(sf::Vector2f(self->data->center_x, self->data->center_y));
}

int UIGridView::set_center(PyUIGridViewObject* self, PyObject* value, void* closure)
{
    sf::Vector2f vec = PyObject_to_sfVector2f(value, "center");
    if (PyErr_Occurred()) return -1;
    if (!self->data->checkVec2Target("center", vec)) return -1;  // the camera invariant (#558)
    self->data->center_x = vec.x;
    self->data->center_y = vec.y;
    self->data->camera_is_default = false;
    return 0;
}

PyObject* UIGridView::get_zoom(PyUIGridViewObject* self, void* closure)
{
    return PyFloat_FromDouble(self->data->zoom);
}

int UIGridView::set_zoom(PyUIGridViewObject* self, PyObject* value, void* closure)
{
    float val = 0.0f;
    if (!mcrf::to_float(value, val, "zoom")) return -1;
    {
        double cx, cy;
        effectiveCenter(*self->data, val, self->data->box.getSize().x, self->data->box.getSize().y, cx, cy);
        if (!cameraOk(val, self->data->box.getSize().x, self->data->box.getSize().y, cx, cy)) return -1;
    }
    self->data->zoom = static_cast<float>(val);
    if (self->data->camera_is_default) self->data->applyDefaultCamera();  // #530
    self->data->markDirty();
    return 0;
}

// #361 - `size` and `center_camera()` were NEVER on the view. They resolved, via
// getattro delegation, to the internal UIGrid's copies -- the ghost camera nobody
// renders -- so `grid.size = (w, h)` and `grid.center_camera(...)` were SILENT
// NO-OPS on the widget the user was actually looking at. Deleting the ghost is
// what surfaced them.
PyObject* UIGridView::get_size(PyUIGridViewObject* self, void* closure)
{
    return PyVector(self->data->box.getSize()).pyObject();
}

int UIGridView::set_size(PyUIGridViewObject* self, PyObject* value, void* closure)
{
    sf::Vector2f size;
    if (!mcrf::to_vector2f(value, size, "size")) return -1;
    if (!self->data->checkSize(size)) return -1;  // the camera invariant (#558)
    self->data->assignSize(size);  // #426: shared with animation
    return 0;
}

PyObject* UIGridView::py_center_camera(PyUIGridViewObject* self, PyObject* args)
{
    PyObject* pos_arg = nullptr;
    if (!PyArg_ParseTuple(args, "|O", &pos_arg)) return nullptr;

    if (pos_arg == nullptr || pos_arg == Py_None) {
        self->data->center_camera();
        Py_RETURN_NONE;
    }

    // Held references, Vector by type, nan/inf ValueError, errors name the argument (#540).
    float tile_x, tile_y;
    if (!PyPositionHelper::FromObject(pos_arg, &tile_x, &tile_y, "center_camera() position")) return nullptr;
    {
        // the centre it would set is tile * render cell size (view pixels): the camera invariant (#558)
        const sf::Vector2i cell_px = self->data->cellSize();
        const sf::Vector2f target(static_cast<float>(tile_x * (double)cell_px.x),
                                  static_cast<float>(tile_y * (double)cell_px.y));
        if (!self->data->checkVec2Target("center", target)) return nullptr;
    }
    self->data->center_camera(tile_x, tile_y);
    Py_RETURN_NONE;
}

PyObject* UIGridView::get_fill_color(PyUIGridViewObject* self, void* closure)
{
    auto type = &mcrfpydef::PyColorType;
    auto obj = (PyColorObject*)type->tp_alloc(type, 0);
    if (obj) obj->data = self->data->fill_color;
    return (PyObject*)obj;
}

int UIGridView::set_fill_color(PyUIGridViewObject* self, PyObject* value, void* closure)
{
    sf::Color color;
    if (!PyColor::to_color(value, color)) return -1;  // #450: was clamp / 1.5->255 / None->White
    self->data->fill_color = color;
    self->data->markDirty();
    return 0;
}

// =========================================================================
// Perspective (#355 fix): OWNED BY THE VIEW. The FOV overlay is drawn by
// UIGridView::render, so the state it gates on must live here -- previously
// `grid.perspective` fell through getattro to the internal _GridData and wrote
// PyGridData::perspective_enabled, which render() never read: the overlay was dead.
// Per-view ownership is also the correct semantics for shared GridData (#359):
// two views of one map can follow two different entities' FOV.
// =========================================================================
PyObject* UIGridView::get_perspective(PyUIGridViewObject* self, void* closure)
{
    auto locked = self->data->perspective_entity.lock();
    if (!locked) Py_RETURN_NONE;

    // to_python() returns the cached wrapper when one is alive, preserving
    // Entity subclass identity (#266).
    return mcrf::to_python(locked);
}

int UIGridView::set_perspective(PyUIGridViewObject* self, PyObject* value, void* closure)
{
    if (value == Py_None) {
        self->data->perspective_entity.reset();
        self->data->perspective_enabled = false;
        self->data->markDirty();
        return 0;
    }

    if (!PyObject_TypeCheck(value, &mcrfpydef::PyUIEntityType)) {
        PyErr_SetString(PyExc_TypeError, "perspective must be an Entity or None");
        return -1;
    }

    PyUIEntityObject* entity_obj = (PyUIEntityObject*)value;
    self->data->perspective_entity = entity_obj->data;
    self->data->perspective_enabled = true;
    self->data->markDirty();
    return 0;
}

PyObject* UIGridView::get_perspective_enabled(PyUIGridViewObject* self, void* closure)
{
    return PyBool_FromLong(self->data->perspective_enabled);
}

int UIGridView::set_perspective_enabled(PyUIGridViewObject* self, PyObject* value, void* closure)
{
    int enabled = PyObject_IsTrue(value);
    if (enabled == -1) return -1;
    self->data->perspective_enabled = enabled;
    self->data->markDirty();
    return 0;
}

// #453: a view has no texture of its own (yet; see #454). `texture` is its GridData's,
// read and written through, so `grid.texture = t` restyles the map.
PyObject* UIGridView::get_texture(PyUIGridViewObject* self, void* closure)
{
    if (!self->data->grid_data) Py_RETURN_NONE;
    return PyTexture::pyobject_for(self->data->grid_data->getTexture());
}

int UIGridView::set_texture(PyUIGridViewObject* self, PyObject* value, void* closure)
{
    if (!self->data->grid_data) {
        PyErr_SetString(PyExc_ValueError, "this view has no GridData to give a texture");
        return -1;
    }
    return PyGridData::assign_texture(self->data->grid_data, value);
}

// #602: cell_size is the GridData's, read and written through (R3, #454). It worked before only
// through getattro delegation, so dir(), the docs, the stubs and the manifest did not list it.
PyObject* UIGridView::get_cell_size(PyUIGridViewObject* self, void* closure)
{
    if (!self->data->grid_data) Py_RETURN_NONE;
    mcrf::PyRef grid(get_grid(self, nullptr));
    if (!grid) return nullptr;
    return PyGridData::get_cell_size((PyGridDataObject*)grid.get(), nullptr);
}

int UIGridView::set_cell_size(PyUIGridViewObject* self, PyObject* value, void* closure)
{
    if (!self->data->grid_data) {
        if (!value) {
            PyErr_SetString(PyExc_TypeError, "cannot delete cell_size; assign None to unset it");
            return -1;
        }
        PyErr_SetString(PyExc_ValueError, "this view has no GridData to give a cell_size");
        return -1;
    }
    mcrf::PyRef grid(get_grid(self, nullptr));
    if (!grid) return -1;
    return PyGridData::set_cell_size((PyGridDataObject*)grid.get(), value, nullptr);
}

// =========================================================================
// #454 (R3): the view-level texture and cell size
// =========================================================================
int UIGridView::applyViewOverrides(std::shared_ptr<PyTexture> tex, std::optional<sf::Vector2i> cell)
{
    const sf::Vector2i old = cellSize();
    std::swap(view_texture, tex);
    std::swap(view_cell_size, cell);
    const sf::Vector2i now = cellSize();
    if (old != now && !checkCellSize(old, now)) {   // the camera invariant (#558): nothing changes
        std::swap(view_texture, tex);
        std::swap(view_cell_size, cell);
        return -1;
    }
    if (old != now) onCellSizeChanged(old, now);    // marks the view dirty
    else markDirty();
    return 0;
}

PyObject* UIGridView::get_view_texture(PyUIGridViewObject* self, void* closure)
{
    return PyTexture::pyobject_for(self->data->view_texture);   // None when inheriting
}

int UIGridView::set_view_texture(PyUIGridViewObject* self, PyObject* value, void* closure)
{
    if (!value) {
        PyErr_SetString(PyExc_TypeError, "cannot delete view_texture; assign None to inherit");
        return -1;
    }
    std::shared_ptr<PyTexture> tex;
    if (value != Py_None) {
        int is_texture = PyObject_TypeCheck(value, &mcrfpydef::PyTextureType);
        if (!is_texture || !((PyTextureObject*)value)->data) {
            PyErr_SetString(PyExc_TypeError, "view_texture must be a mcrfpy.Texture or None");
            return -1;
        }
        tex = ((PyTextureObject*)value)->data;
    }
    return self->data->applyViewOverrides(tex, self->data->view_cell_size);
}

PyObject* UIGridView::get_view_cell_size(PyUIGridViewObject* self, void* closure)
{
    if (!self->data->view_cell_size) Py_RETURN_NONE;
    const sf::Vector2i c = *self->data->view_cell_size;
    return PyVector(sf::Vector2f((float)c.x, (float)c.y)).pyObject();
}

// A positive whole number of pixels, as GridData.cell_size takes.
static bool view_cell_extent(double v, const char* what, int& out)
{
    if (!(v >= 1.0) || v != std::floor(v) || v > 65536.0) {
        char got[32];
        snprintf(got, sizeof got, "%g", v);
        PyErr_Format(PyExc_ValueError, "%s must be a whole number of pixels from 1 to 65536 (got %s)",
                     what, got);
        return false;
    }
    out = (int)v;
    return true;
}

static bool parse_view_cell_size(PyObject* value, std::optional<sf::Vector2i>& out)
{
    if (value == Py_None) { out = std::nullopt; return true; }
    sf::Vector2f v;
    if (!mcrf::to_vector2f(value, v, "view_cell_size")) return false;
    int w = 0, h = 0;
    if (!view_cell_extent(v.x, "view_cell_size.x", w) || !view_cell_extent(v.y, "view_cell_size.y", h)) return false;
    out = sf::Vector2i(w, h);
    return true;
}

int UIGridView::set_view_cell_size(PyUIGridViewObject* self, PyObject* value, void* closure)
{
    if (!value) {
        PyErr_SetString(PyExc_TypeError, "cannot delete view_cell_size; assign None to inherit");
        return -1;
    }
    std::optional<sf::Vector2i> cell;
    if (!parse_view_cell_size(value, cell)) return -1;
    return self->data->applyViewOverrides(self->data->view_texture, cell);
}

PyObject* UIGridView::get_render_cell_size(PyUIGridViewObject* self, void* closure)
{
    const sf::Vector2i c = self->data->cellSize();
    return PyVector(sf::Vector2f((float)c.x, (float)c.y)).pyObject();
}

// Float member getters/setters for GridView-specific float members (center_x, center_y, zoom, camera_rotation)
PyObject* UIGridView::get_float_member_gv(PyUIGridViewObject* self, void* closure)
{
    auto member_offset = (int)(intptr_t)closure;
    float value;
    switch (member_offset) {
        case 4: value = self->data->center_x; break;
        case 5: value = self->data->center_y; break;
        case 6: value = self->data->zoom; break;
        case 7: value = self->data->camera_rotation; break;
        default: PyErr_SetString(PyExc_RuntimeError, "Invalid member offset"); return NULL;
    }
    return PyFloat_FromDouble(value);
}

int UIGridView::set_float_member_gv(PyUIGridViewObject* self, PyObject* value, void* closure)
{
    float val;
    auto member_offset = (int)(intptr_t)closure;
    static const char* const gv_names[] = {"?", "?", "?", "?", "center_x", "center_y", "zoom", "camera_rotation"};
    if (!mcrf::to_float(value, val, (member_offset >= 4 && member_offset <= 7) ? gv_names[member_offset] : "value")) return -1;
    switch (member_offset) {
        case 4:
            if (!self->data->checkFloatTarget("center_x", val)) return -1;  // the camera invariant (#558)
            self->data->center_x = val; self->data->camera_is_default = false; break;
        case 5:
            if (!self->data->checkFloatTarget("center_y", val)) return -1;
            self->data->center_y = val; self->data->camera_is_default = false; break;
        case 6:
            if (!self->data->checkFloatTarget("zoom", val)) return -1;
            self->data->zoom = val;
            break;
        case 7: self->data->camera_rotation = val; break;
        default: PyErr_SetString(PyExc_RuntimeError, "Invalid member offset"); return -1;
    }
    self->data->markDirty();
    return 0;
}

// =========================================================================
// #355 - Cell input machinery (moved verbatim from UIGrid, retargeted to the view)
// =========================================================================

// Helper to create typed cell callback arguments: (Vector, MouseButton, InputState)
static PyObject* createCellCallbackArgs(sf::Vector2i cell, const std::string& button, const std::string& action) {
    PyObject* cell_pos = PyObject_CallFunction((PyObject*)&mcrfpydef::PyVectorType, "ff", (float)cell.x, (float)cell.y);
    if (!cell_pos) {
        PyErr_Print();
        return nullptr;
    }

    // #428: the shared conversions. This file used to carry its own table, which
    // mapped the scroll wheel to 3/4 -- MouseButton.X1/X2.
    PyObject* button_enum = PyMouseButton::from_action_name(button);
    if (!button_enum) {
        Py_DECREF(cell_pos);
        PyErr_Print();
        return nullptr;
    }

    PyObject* action_enum = PyInputState::from_action_type(action);
    if (!action_enum) {
        Py_DECREF(cell_pos);
        Py_DECREF(button_enum);
        PyErr_Print();
        return nullptr;
    }

    PyObject* args = Py_BuildValue("(OOO)", cell_pos, button_enum, action_enum);
    Py_DECREF(cell_pos);
    Py_DECREF(button_enum);
    Py_DECREF(action_enum);
    return args;
}

// #230 - Helper to create cell hover callback arguments: (Vector) only
static PyObject* createCellHoverArgs(sf::Vector2i cell) {
    PyObject* cell_pos = PyObject_CallFunction((PyObject*)&mcrfpydef::PyVectorType, "ii", cell.x, cell.y);
    if (!cell_pos) {
        PyErr_Print();
        return nullptr;
    }

    PyObject* args = Py_BuildValue("(O)", cell_pos);
    Py_DECREF(cell_pos);
    return args;
}

// #142 - Refresh cell callback cache for Python subclass method support
void UIGridView::refreshCellCallbackCache(PyObject* pyObj) {
    if (!pyObj || !is_python_subclass) {
        cell_callback_cache.valid = false;
        return;
    }

    // Get the class's callback generation counter
    PyObject* cls = (PyObject*)Py_TYPE(pyObj);
    uint32_t current_gen = 0;
    PyObject* gen_obj = PyObject_GetAttrString(cls, "_mcrf_callback_gen");
    if (gen_obj) {
        current_gen = static_cast<uint32_t>(PyLong_AsUnsignedLong(gen_obj));
        Py_DECREF(gen_obj);
    } else {
        PyErr_Clear();
    }

    if (cell_callback_cache.valid && cell_callback_cache.generation == current_gen) {
        return; // Cache is fresh
    }

    cell_callback_cache.has_on_cell_click = false;
    cell_callback_cache.has_on_cell_enter = false;
    cell_callback_cache.has_on_cell_exit = false;

    // Walk the class hierarchy down to (but not including) the base Grid type.
    // #355: sentinel is PyUIGridViewType -- mcrfpy.Grid IS UIGridView.
    PyTypeObject* type = Py_TYPE(pyObj);
    while (type && type != &mcrfpydef::PyUIGridViewType && type != &PyBaseObject_Type) {
        if (type->tp_dict) {
            if (!cell_callback_cache.has_on_cell_click) {
                PyObject* method = PyDict_GetItemString(type->tp_dict, "on_cell_click");
                if (method && PyCallable_Check(method)) {
                    cell_callback_cache.has_on_cell_click = true;
                }
            }
            if (!cell_callback_cache.has_on_cell_enter) {
                PyObject* method = PyDict_GetItemString(type->tp_dict, "on_cell_enter");
                if (method && PyCallable_Check(method)) {
                    cell_callback_cache.has_on_cell_enter = true;
                }
            }
            if (!cell_callback_cache.has_on_cell_exit) {
                PyObject* method = PyDict_GetItemString(type->tp_dict, "on_cell_exit");
                if (method && PyCallable_Check(method)) {
                    cell_callback_cache.has_on_cell_exit = true;
                }
            }
        }
        type = type->tp_base;
    }

    cell_callback_cache.generation = current_gen;
    cell_callback_cache.valid = true;
}

// Fire cell click callback with full signature (cell_pos, button, action)
bool UIGridView::fireCellClick(sf::Vector2i cell, const std::string& button, const std::string& action) {
    // Try property-assigned callback first
    if (on_cell_click_callable && !on_cell_click_callable->isNone()) {
        PyObject* args = createCellCallbackArgs(cell, button, action);
        if (args) {
            PyObject* result = PyObject_CallObject(on_cell_click_callable->borrow(), args);
            Py_DECREF(args);
            if (!result) {
                mcrf::print_callback_error("Cell click");
            } else {
                Py_DECREF(result);
            }
            return true;
        }
    }

    // Try Python subclass method
    if (is_python_subclass) {
        PyObject* pyObj = mcrf::live_wrapper(this->serial_number);
        if (pyObj) {
            refreshCellCallbackCache(pyObj);
            if (cell_callback_cache.has_on_cell_click) {
                PyObject* method = PyObject_GetAttrString(pyObj, "on_cell_click");
                if (method && PyCallable_Check(method)) {
                    PyObject* args = createCellCallbackArgs(cell, button, action);
                    if (args) {
                        PyObject* result = PyObject_CallObject(method, args);
                        Py_DECREF(args);
                        Py_DECREF(method);
                        Py_DECREF(pyObj);
                        if (!result) {
                            mcrf::print_callback_error("Cell click method");
                        } else {
                            Py_DECREF(result);
                        }
                        return true;
                    }
                }
                Py_XDECREF(method);
            }
            Py_DECREF(pyObj);
        }
    }
    return false;
}

// #230 - Fire cell enter callback with position-only signature (cell_pos)
bool UIGridView::fireCellEnter(sf::Vector2i cell) {
    if (on_cell_enter_callable && !on_cell_enter_callable->isNone()) {
        on_cell_enter_callable->call(cell);
        return true;
    }

    if (is_python_subclass) {
        PyObject* pyObj = mcrf::live_wrapper(this->serial_number);
        if (pyObj) {
            refreshCellCallbackCache(pyObj);
            if (cell_callback_cache.has_on_cell_enter) {
                PyObject* method = PyObject_GetAttrString(pyObj, "on_cell_enter");
                if (method && PyCallable_Check(method)) {
                    PyObject* args = createCellHoverArgs(cell);
                    if (args) {
                        PyObject* result = PyObject_CallObject(method, args);
                        Py_DECREF(args);
                        Py_DECREF(method);
                        Py_DECREF(pyObj);
                        if (!result) {
                            mcrf::print_callback_error("Cell enter method");
                        } else {
                            Py_DECREF(result);
                        }
                        return true;
                    }
                }
                Py_XDECREF(method);
            }
            Py_DECREF(pyObj);
        }
    }
    return false;
}

// #230 - Fire cell exit callback with position-only signature (cell_pos)
bool UIGridView::fireCellExit(sf::Vector2i cell) {
    if (on_cell_exit_callable && !on_cell_exit_callable->isNone()) {
        on_cell_exit_callable->call(cell);
        return true;
    }

    if (is_python_subclass) {
        PyObject* pyObj = mcrf::live_wrapper(this->serial_number);
        if (pyObj) {
            refreshCellCallbackCache(pyObj);
            if (cell_callback_cache.has_on_cell_exit) {
                PyObject* method = PyObject_GetAttrString(pyObj, "on_cell_exit");
                if (method && PyCallable_Check(method)) {
                    PyObject* args = createCellHoverArgs(cell);
                    if (args) {
                        PyObject* result = PyObject_CallObject(method, args);
                        Py_DECREF(args);
                        Py_DECREF(method);
                        Py_DECREF(pyObj);
                        if (!result) {
                            mcrf::print_callback_error("Cell exit method");
                        } else {
                            Py_DECREF(result);
                        }
                        return true;
                    }
                }
                Py_XDECREF(method);
            }
            Py_DECREF(pyObj);
        }
    }
    return false;
}

// #355 - UIDrawable input virtuals
bool UIGridView::dispatchCellClick(const std::string& button, const std::string& action)
{
    if (!last_clicked_cell.has_value()) return false;
    sf::Vector2i cell = last_clicked_cell.value();
    last_clicked_cell = std::nullopt;
    return fireCellClick(cell, button, action);
}

void UIGridView::updateHover(sf::Vector2f point, bool hit_allowed)
{
    // point is PARENT-local (same space as click_at); the view's own box position
    // takes it to widget-local, and cellAtLocal applies this view's camera.
    std::optional<sf::Vector2i> new_cell = std::nullopt;
    if (hit_allowed) new_cell = cellAtLocal(point - box.getPosition());
    if (new_cell != hovered_cell) {
        if (hovered_cell.has_value()) fireCellExit(hovered_cell.value());
        if (new_cell.has_value())     fireCellEnter(new_cell.value());
        hovered_cell = new_cell;
    }
}

// =========================================================================
// #355 - Cell callback properties (moved from UIGrid)
// =========================================================================
PyObject* UIGridView::get_on_cell_enter(PyUIGridViewObject* self, void* closure) {
    if (self->data->on_cell_enter_callable) {
        PyObject* cb = self->data->on_cell_enter_callable->borrow();
        Py_INCREF(cb);
        return cb;
    }
    Py_RETURN_NONE;
}

int UIGridView::set_on_cell_enter(PyUIGridViewObject* self, PyObject* value, void* closure) {
    if (value == Py_None) {
        self->data->on_cell_enter_callable.reset();
    } else {
        self->data->on_cell_enter_callable = std::make_unique<PyCellHoverCallable>(value);
    }
    return 0;
}

PyObject* UIGridView::get_on_cell_exit(PyUIGridViewObject* self, void* closure) {
    if (self->data->on_cell_exit_callable) {
        PyObject* cb = self->data->on_cell_exit_callable->borrow();
        Py_INCREF(cb);
        return cb;
    }
    Py_RETURN_NONE;
}

int UIGridView::set_on_cell_exit(PyUIGridViewObject* self, PyObject* value, void* closure) {
    if (value == Py_None) {
        self->data->on_cell_exit_callable.reset();
    } else {
        self->data->on_cell_exit_callable = std::make_unique<PyCellHoverCallable>(value);
    }
    return 0;
}

PyObject* UIGridView::get_on_cell_click(PyUIGridViewObject* self, void* closure) {
    if (self->data->on_cell_click_callable) {
        PyObject* cb = self->data->on_cell_click_callable->borrow();
        Py_INCREF(cb);
        return cb;
    }
    Py_RETURN_NONE;
}

int UIGridView::set_on_cell_click(PyUIGridViewObject* self, PyObject* value, void* closure) {
    if (value == Py_None) {
        self->data->on_cell_click_callable.reset();
    } else {
        self->data->on_cell_click_callable = std::make_unique<PyClickCallable>(value);
    }
    return 0;
}

// #364 - Overlay children. The collection's owner is the VIEW, so UICollection::append
// parents each child to a drawable that is actually in the scene graph: its dirty push
// then reaches this view and every caching ancestor above it.
PyObject* UIGridView::get_children(PyUIGridViewObject* self, void* closure)
{
    // #430: the cache key is the view's own UIDrawable::children_serial.
    return UICollection::pyobject_for(self->data->children_serial, self->data->children,
                                      self->data, {});
}

PyObject* UIGridView::get_hovered_cell(PyUIGridViewObject* self, void* closure) {
    if (self->data->hovered_cell.has_value()) {
        return Py_BuildValue("(ii)", self->data->hovered_cell->x, self->data->hovered_cell->y);
    }
    Py_RETURN_NONE;
}

// =========================================================================
// Subscript protocol: grid[x, y] -> GridPoint (delegates to GridData).
// Setitem raises TypeError (GridPoints are views, not assignable).
// =========================================================================
PyObject* UIGridView::subscript(PyUIGridViewObject* self, PyObject* key)
{
    // #558: convert the key FIRST (its __index__ is user code that can set view.grid_data = None),
    // then check the state and take a COPY of the map's shared_ptr, not a reference to the member.
    int x, y;
    if (!PyPosition_FromObjectInt(key, &x, &y, "Grid index")) return NULL;  // floors, range-checked (#540)
    if (!self->data || !self->data->grid_data) {
        PyErr_SetString(PyExc_RuntimeError, "Grid has no underlying data");
        return NULL;
    }

    const std::shared_ptr<GridData> grid_data = self->data->grid_data;
    if (x < 0 || x >= grid_data->grid_w) {
        PyErr_Format(PyExc_IndexError, "x index %d is out of range [0, %d)",
            x, grid_data->grid_w);
        return NULL;
    }
    if (y < 0 || y >= grid_data->grid_h) {
        PyErr_Format(PyExc_IndexError, "y index %d is out of range [0, %d)",
            y, grid_data->grid_h);
        return NULL;
    }

    auto type = &mcrfpydef::PyUIGridPointType;
    auto obj = (PyUIGridPointObject*)type->tp_alloc(type, 0);
    if (!obj) return NULL;
    obj->grid = grid_data;  // #361: the GridPoint holds the map directly
    obj->x = x;
    obj->y = y;
    return (PyObject*)obj;
}

int UIGridView::subscript_assign(PyUIGridViewObject* self, PyObject* key, PyObject* value)
{
    (void)self; (void)key; (void)value;
    PyErr_SetString(PyExc_TypeError,
        "Grid points are not assignable; modify properties on the returned point");
    return -1;
}

PyMappingMethods UIGridView::mpmethods = {
    .mp_length = NULL,
    .mp_subscript = (binaryfunc)UIGridView::subscript,
    .mp_ass_subscript = (objobjargproc)UIGridView::subscript_assign,
};

// #252: PyObjectType typedef for UIDRAWABLE_* macros
typedef PyUIGridViewObject PyObjectType;

// Methods and getsetters arrays
PyMethodDef UIGridView_all_methods[] = {
    UIDRAWABLE_METHODS,
    {"center_camera", (PyCFunction)UIGridView::py_center_camera, METH_VARARGS,
     MCRF_METHOD(GridView, center_camera,
         MCRF_SIG("(pos: tuple = None)", "None"),
         MCRF_DESC("Point this view's camera at a tile, or at the middle of the map when "
                   "called with no argument.")
         MCRF_ARGS_START
         MCRF_ARG("pos", "(tile_x, tile_y) to center on. Offset by 0.5 to aim at a tile's "
                         "middle rather than its top-left corner.")
         MCRF_NOTE("The camera belongs to the VIEW, not the map: two views of one GridData "
                   "pan independently.")
         MCRF_NOTE("Until a camera is set, the default puts cell (0, 0) at the widget's "
                   "top-left at the current zoom (setting zoom later keeps it so). Maps "
                   "larger than the widget need this call to show anything but their corner.")
     )},
    {NULL}
};

// GridView getsetters for view-specific AND UIDrawable base properties.
// Data properties (entities, grid_size, layers, etc.) are accessed via getattro delegation.
PyGetSetDef UIGridView::getsetters[] = {
    {"grid_data", (getter)UIGridView::get_grid, (setter)UIGridView::set_grid,
     MCRF_PROPERTY(grid_data, "The underlying grid data object (Grid | None). Used for multi-view scenarios where multiple GridViews share one Grid."), NULL},
    {"children", (getter)UIGridView::get_children, NULL,
     MCRF_PROPERTY(children,
         "UICollection of UIDrawable children such as speech bubbles, effects, and range "
         "indicators anchored to grid content (UICollection, read-only)."
         MCRF_NOTE(
             "Grid children are positioned in the grid's pixel-world coordinates -- the same "
             "origin as Entity positions -- NOT in the grid widget's screen-space pixels. They "
             "pan and zoom with the grid camera (center, zoom), so a child placed near an "
             "entity stays near that entity as the camera moves. This differs from "
             "Frame.children, which are frame-local: since a Frame cannot pan its content, "
             "Frame children are effectively already in screen coordinates. If you want UI "
             "that floats over the grid regardless of camera position (e.g. a HUD), do not use "
             "Grid.children -- add a sibling Frame with the same pos/size as the Grid instead."
         )
         MCRF_NOTE(
             "Children belong to the VIEW, not to the shared grid data: they are overlays drawn "
             "through this camera, so two views over one grid have independent children (a "
             "minimap does not inherit the main view's speech bubbles) while sharing every "
             "entity. Entities are the world contents; children are annotations over them."
         )
         MCRF_LINK("docs/grid-coordinate-spaces.md", "Grid Coordinate Spaces & Overlay Pattern")
     ), NULL},
    {"center", (getter)UIGridView::get_center, (setter)UIGridView::set_center,
     MCRF_PROPERTY(center, "Camera center point in pixel coordinates (Vector). Setting a centre beyond +/-536870911 raises ValueError; an animation that passes it is capped at the limit for those ticks."), NULL},
    {"size", (getter)UIGridView::get_size, (setter)UIGridView::set_size,
     MCRF_PROPERTY(size, "Size of the grid widget in pixels as (w, h) (Vector). This is the "
                         "viewport, not the map: the map's dimensions are grid_size."), NULL},
    {"zoom", (getter)UIGridView::get_zoom, (setter)UIGridView::set_zoom,
     MCRF_PROPERTY(zoom, "Zoom level for rendering (float). Values greater than 1.0 magnify; less than 1.0 shrink. "
                       "Setting a zoom below size / 536870911 raises ValueError; an animation that overshoots below it (back, elastic) displays that minimum for those ticks."), NULL},
    {"fill_color", (getter)UIGridView::get_fill_color, (setter)UIGridView::set_fill_color,
     MCRF_PROPERTY(fill_color, "Background fill color (Color). Drawn behind all tiles and entities."), NULL},
    // #318/#252: this type is exposed as BOTH mcrfpy.Grid and mcrfpy.GridView, so the
    // docstring is kept type-neutral (accurate for either name).
    {"texture", (getter)UIGridView::get_texture, (setter)UIGridView::set_texture,
     MCRF_PROPERTY(texture, "The GridData's tile atlas (Texture | None); setting it sets the data's. "
                            "Layers and entities with no texture of their own draw with it. Setting one "
                            "sets cell_size to its sprite size unless cell_size was assigned; a view left at "
                            "its default size follows the cells, grid_size does not change. A view's own "
                            "texture is view_texture."), NULL},
    {"cell_size", (getter)UIGridView::get_cell_size, (setter)UIGridView::set_cell_size,
     MCRF_PROPERTY(cell_size, "The GridData's cell size (Vector | None), read and written through: the "
                              "size the data calculates in (entity x/y/pos). Assigning it sets the data's; "
                              "None follows its texture again. A view at its default size follows it. The "
                              "size this view draws at is render_cell_size (see view_cell_size). None "
                              "when the view has no GridData."), NULL},
    {"view_texture", (getter)UIGridView::get_view_texture, (setter)UIGridView::set_view_texture,
     MCRF_PROPERTY(view_texture, "This view's own tile atlas (Texture | None). Layers and entities drawn "
                                 "here with no texture of their own use it instead of the GridData's "
                                 "texture; None (the default) inherits the data's. Unless view_cell_size "
                                 "is set, the view draws at its sprite size. A view_texture that differs "
                                 "from the data's warns once (TextureWarning)."), NULL},
    {"view_cell_size", (getter)UIGridView::get_view_cell_size, (setter)UIGridView::set_view_cell_size,
     MCRF_PROPERTY(view_cell_size, "The cell size this view draws at (Vector | None), in whole pixels from 1 "
                                   "to 65536. Sprites stretch to it; the camera (center), the default size "
                                   "and hit testing use it. The GridData keeps calculating in its own "
                                   "cell_size (entity x/y/pos). None (the default) inherits: view_texture's "
                                   "sprite size, else the data's cell_size."), NULL},
    {"render_cell_size", (getter)UIGridView::get_render_cell_size, NULL,
     MCRF_PROPERTY(render_cell_size, "The cell size this view draws at (Vector, read-only): view_cell_size, "
                                     "else view_texture's sprite size, else the GridData's cell_size."), NULL},
    // UIDrawable base properties - applied to GridView (the rendered object)
    {"pos", (getter)UIDrawable::get_pos, (setter)UIDrawable::set_pos,
     MCRF_PROPERTY(pos, "Position of the grid as Vector (Vector)."), (void*)PyObjectsEnum::UIGRIDVIEW},
    {"x", (getter)UIDrawable::get_float_member, (setter)UIDrawable::set_float_member,
     MCRF_PROPERTY(x, "Top-left corner X-coordinate (float)."), (void*)((intptr_t)PyObjectsEnum::UIGRIDVIEW << 8 | 0)},
    {"y", (getter)UIDrawable::get_float_member, (setter)UIDrawable::set_float_member,
     MCRF_PROPERTY(y, "Top-left corner Y-coordinate (float)."), (void*)((intptr_t)PyObjectsEnum::UIGRIDVIEW << 8 | 1)},
    {"w", (getter)UIDrawable::get_float_member, (setter)UIDrawable::set_float_member,
     MCRF_PROPERTY(w, "Visible widget width (float)."), (void*)((intptr_t)PyObjectsEnum::UIGRIDVIEW << 8 | 2)},
    {"h", (getter)UIDrawable::get_float_member, (setter)UIDrawable::set_float_member,
     MCRF_PROPERTY(h, "Visible widget height (float)."), (void*)((intptr_t)PyObjectsEnum::UIGRIDVIEW << 8 | 3)},
    {"center_x", (getter)UIGridView::get_float_member_gv, (setter)UIGridView::set_float_member_gv,
     MCRF_PROPERTY(center_x, "Camera center X-coordinate in pixel space (float)."), (void*)4},
    {"center_y", (getter)UIGridView::get_float_member_gv, (setter)UIGridView::set_float_member_gv,
     MCRF_PROPERTY(center_y, "Camera center Y-coordinate in pixel space (float)."), (void*)5},
    {"camera_rotation", (getter)UIGridView::get_float_member_gv, (setter)UIGridView::set_float_member_gv,
     MCRF_PROPERTY(camera_rotation, "Rotation of grid contents around camera center in degrees (float)."), (void*)7},
    {"on_click", (getter)UIDrawable::get_click, (setter)UIDrawable::set_click,
     MCRF_PROPERTY(on_click, "Callable executed when object is clicked (Callable | None)."), (void*)PyObjectsEnum::UIGRIDVIEW},
    {"z_index", (getter)UIDrawable::get_int, (setter)UIDrawable::set_int,
     MCRF_PROPERTY(z_index, "Z-order for rendering (int). Lower values are rendered first."), (void*)PyObjectsEnum::UIGRIDVIEW},
    {"name", (getter)UIDrawable::get_name, (setter)UIDrawable::set_name,
     MCRF_PROPERTY(name, "Name for finding elements (str)."), (void*)PyObjectsEnum::UIGRIDVIEW},
    UIDRAWABLE_GETSETTERS,
    UIDRAWABLE_PARENT_GETSETTERS(PyObjectsEnum::UIGRIDVIEW),
    UIDRAWABLE_ALIGNMENT_GETSETTERS(PyObjectsEnum::UIGRIDVIEW),
    UIDRAWABLE_ROTATION_GETSETTERS(PyObjectsEnum::UIGRIDVIEW),
    UIDRAWABLE_SHADER_GETSETTERS(PyObjectsEnum::UIGRIDVIEW),
    // #355 - cell input properties (moved from _GridData to the view)
    {"on_cell_enter", (getter)UIGridView::get_on_cell_enter, (setter)UIGridView::set_on_cell_enter,
     MCRF_PROPERTY(on_cell_enter, "Callback when mouse enters a grid cell (Callable | None). Called with (cell_pos: Vector)."), NULL},
    {"on_cell_exit", (getter)UIGridView::get_on_cell_exit, (setter)UIGridView::set_on_cell_exit,
     MCRF_PROPERTY(on_cell_exit, "Callback when mouse exits a grid cell (Callable | None). Called with (cell_pos: Vector)."), NULL},
    {"on_cell_click", (getter)UIGridView::get_on_cell_click, (setter)UIGridView::set_on_cell_click,
     MCRF_PROPERTY(on_cell_click, "Callback when a grid cell is clicked (Callable | None). Called with (cell_pos: Vector, button: MouseButton, action: InputState)."), NULL},
    {"hovered_cell", (getter)UIGridView::get_hovered_cell, NULL,
     MCRF_PROPERTY(hovered_cell, "Currently hovered cell as (x, y) tuple, or None if not hovering (tuple | None, read-only)."), NULL},
    // #355 - perspective moved from _GridData to the view: render() draws the FOV
    // overlay, so the view must own the state it gates on. Per-view, so two views
    // of one grid can follow different entities.
    {"perspective", (getter)UIGridView::get_perspective, (setter)UIGridView::set_perspective,
     MCRF_PROPERTY(perspective,
         "Entity whose perspective_map drives fog-of-war rendering in this view (Entity | None). "
         "Setting an entity enables perspective mode; setting None disables it. "
         "Cells the entity has never seen are drawn black, discovered-but-not-visible cells dimmed."), NULL},
    {"perspective_enabled", (getter)UIGridView::get_perspective_enabled, (setter)UIGridView::set_perspective_enabled,
     MCRF_PROPERTY(perspective_enabled,
         "Whether this view renders the perspective/FOV overlay (bool). "
         "Set automatically when assigning perspective; set False to show the whole map without clearing the entity."), NULL},
    {NULL}
};

// #441: cell callbacks, children, and the map. The cached GridData wrapper (#348) is
// a strong ref the view owns; that wrapper then speaks for the GridData (see
// PyGridData's tp_traverse, which counts this view as one of its keepers). With no
// cached wrapper, the view speaks for a GridData only it holds.
int UIGridView::traverseOwned(visitproc visit, void* arg)
{
    MCRF_VISIT(UIDrawable::traverseOwned(visit, arg));
    MCRF_VISIT(mcrf::visit_callable(on_cell_enter_callable, visit, arg));
    MCRF_VISIT(mcrf::visit_callable(on_cell_exit_callable, visit, arg));
    MCRF_VISIT(mcrf::visit_callable(on_cell_click_callable, visit, arg));
    MCRF_VISIT(traverseChildren(children, this, nullptr, visit, arg));
    if (cached_grid_wrapper) {
        Py_VISIT(cached_grid_wrapper);
    } else if (grid_data && grid_data.use_count() == 1) {
        MCRF_VISIT(grid_data->traverseOwned(visit, arg));
    }
    return 0;
}

void UIGridView::clearOwned()
{
    UIDrawable::clearOwned();
    on_cell_enter_callable.reset();
    on_cell_exit_callable.reset();
    on_cell_click_callable.reset();
    clearChildren(children, this, nullptr);
    if (cached_grid_wrapper) {
        Py_CLEAR(cached_grid_wrapper);
    } else if (grid_data && grid_data.use_count() == 1) {
        grid_data->clearOwned();
    }
}
