#pragma once
#include "Common.h"
#include "render/RenderContext.h"   // #755: what render() draws through
#include "Python.h"
#include "structmember.h"
#include "PyWrap.h"     // #651: mcrf::PyIdentityPin
#include <libtcod.h>
#include <memory>
#include <vector>
#include <string>

// Forward declarations
class GridData;
class GridData;
class PyTexture;
class UIEntity;

// Include PyTexture.h for PyTextureObject (typedef, not struct)
#include "PyTexture.h"

// Layer type enumeration
enum class GridLayerType {
    Color,
    Tile
};

// Abstract base class for grid layers
class GridLayer {
public:
    // Chunk size for per-chunk render-cache dirty tracking (render-only; logic
    // cell storage is dense planes on GridData since #332)
    static constexpr int CHUNK_SIZE = 64;

    GridLayerType type;
    std::string name;      // #150 - Layer name for GridPoint property access
    int z_index;           // <= 0 = below entities (ground level), > 0 = above entities
    int grid_x, grid_y;    // Dimensions
    GridData* parent_grid;   // Parent grid reference (#252: GridData, not UIGrid)
    bool visible;          // Visibility flag

    // #701: where the layer is drawn, in grid cells (fractions allowed): layer cell (x, y)
    // draws at grid position (x + offset.x, y + offset.y). Drawing only: the layer's data,
    // GridPoint data and the grid's cell callbacks stay in their own cells. Finite (the
    // setters check). Changed only by setOffset(), which recomposites and repaints no chunk.
    mcrf::Vector2f offset{0.0f, 0.0f};
    void setOffset(const mcrf::Vector2f& value);

    // #701: the view a layer is drawn into, in grid cells: [left, right) x [top, bottom),
    // unclamped (the view's 2-cell margin included). visibleChunks() moves it into the
    // layer's own cells by `offset` (floor), clamps it to the layer, and gives the inclusive
    // chunk range; false when no chunk of the layer is in view.
    struct ViewCells { double left, top, right, bottom; };
    struct ChunkRange { int left, top, right, bottom; };
    bool visibleChunks(const ViewCells& view, ChunkRange& out) const;

    // #701: animate("offset", ...) (PyAnimate.h's target interface). "offset" is the one
    // animatable property; every other name and type answers false.
    bool hasProperty(const std::string& name) const { return name == "offset"; }
    bool getProperty(const std::string& name, mcrf::Vector2f& value) const;
    bool getProperty(const std::string&, float&) const { return false; }
    bool getProperty(const std::string&, int&) const { return false; }
    bool getProperty(const std::string&, mcrf::Color&) const { return false; }
    bool getProperty(const std::string&, std::string&) const { return false; }
    bool setProperty(const std::string& name, const mcrf::Vector2f& value);
    bool setProperty(const std::string&, float) { return false; }
    bool setProperty(const std::string&, int) { return false; }
    bool setProperty(const std::string&, const mcrf::Color&) { return false; }
    bool setProperty(const std::string&, const std::string&) { return false; }
    bool checkFloatTarget(const std::string&, float) const { return true; }
    // A delta end beyond float range is a ValueError, as assigning it is.
    bool checkVec2Target(const std::string& name, const mcrf::Vector2f& final_value) const;

    // Chunk dimensions
    int chunks_x, chunks_y;

    // Per-chunk dirty flags and RenderTextures
    std::vector<bool> chunk_dirty;                              // One flag per chunk
    std::vector<mcrf::render::Target> chunk_textures;           // One render target per chunk (#755 S5)
    std::vector<bool> chunk_texture_initialized;                // Track which textures are created
    // #470: size (w, h) whose create() failed for each chunk, (0, 0) = none. A failed
    // size is not retried (and not re-reported) until the required size changes.
    std::vector<std::pair<unsigned int, unsigned int>> chunk_texture_failed_size;
    int cached_cell_width, cached_cell_height;                  // Cell size used for cached textures
    // #454: the cell size the cached chunks were last drawn at. Views of one GridData can draw
    // at different cell sizes, so a different one redraws them (see syncDrawnCellSize).
    mcrf::Vector2i drawn_cell_size{0, 0};
    void syncDrawnCellSize(int cell_width, int cell_height);

    // #430: PythonObjectCache key for this layer's ColorLayer/TileLayer wrapper
    // (0 = no wrapper yet). Unregistered in ~GridLayer.
    uint64_t serial_number = 0;

    // #651: the Python wrapper, held exactly while a grid holds this layer, as drawables and
    // entities are (#436/#443). The grid's owner reports it to the collector (GridData::
    // traverseOwned), so a layer's owners are its wrapper and a grid that keeps that wrapper
    // alive: the wrapper may then report the layer's callbacks (TerminalLayer). Synced only by
    // syncIdentityPin(); never read it as "the wrapper" (use PyGridLayerAPI::pyobject_for).
    mcrf::PyIdentityPin identity_pin;
    // The one place the pin changes: pinned while parent_grid is set. Called wherever
    // parent_grid changes (GridData::attachLayer/removeLayer/~GridData) and by the converter
    // that makes a wrapper. `pin` false releases it whatever the grid: the wrapper registered
    // for this layer was replaced (a re-run __init__).
    void syncIdentityPin(bool pin = true);

    GridLayer(GridLayerType type, int z_index, int grid_x, int grid_y, GridData* parent);
    virtual ~GridLayer();

    // Mark entire layer as needing re-render
    void markDirty();

    // Change the draw order; re-sorts the parent's layers and repaints
    void setZIndex(int z);

    // Mark specific cell's chunk as dirty
    void markDirty(int cell_x, int cell_y);

    // Mark the chunks covering cells [x1, x2) x [y1, y2) as dirty
    void markDirty(int x1, int y1, int x2, int y2);

    // #427: every content change above ends here. GridData::markDirty() reaches the
    // registered views and their parent chain, so a cache_subtree ancestor repaints.
    // Render-time chunk bookkeeping (ensureChunkTexture) must not call it.
    void notifyGrid();

    // Get chunk index for a cell
    int getChunkIndex(int cell_x, int cell_y) const;

    // Get cell bounds for a chunk
    void getChunkBounds(int chunk_x, int chunk_y, int& start_x, int& start_y, int& end_x, int& end_y) const;

    // Ensure a specific chunk's texture is properly sized
    void ensureChunkTexture(int chunk_idx, int cell_width, int cell_height);
    // #755 S5: repaint chunk `chunk_idx` (its target exists): cleared, then `verts` (chunk
    // coordinates) painted with `texture` (null: vertex colour) and Blend::CachePaint.
    void paintChunk(mcrf::render::RenderContext& ctx, int chunk_idx,
                    const std::vector<mcrf::render::Vertex>& verts, mcrf::render::TextureHandle texture);
    // Composite chunk `chunk_idx` at (dest_x, dest_y) of the current target, scaled by `zoom`,
    // with Blend::Premultiplied (the chunk is premultiplied, #562).
    void drawChunk(mcrf::render::RenderContext& ctx, int chunk_idx, float dest_x, float dest_y, float zoom);

    // Initialize chunk tracking arrays
    void initChunks();

    // Render a specific chunk to its cached texture (called when chunk is dirty). #755: through
    // `ctx`, in a target scope of its own on the chunk's texture.
    virtual void renderChunkToTexture(mcrf::render::RenderContext& ctx, int chunk_x, int chunk_y,
                                      int cell_width, int cell_height) = 0;

    // Render the layer to a RenderTarget with the given transformation parameters
    // Uses cached chunk textures, only re-renders visible dirty chunks
    virtual void render(mcrf::render::RenderContext& ctx,
                       float left_spritepixels, float top_spritepixels,
                       const ViewCells& view,
                       float zoom, int cell_width, int cell_height) = 0;

    // Resize the layer (reallocates storage and reinitializes chunks)
    virtual void resize(int new_grid_x, int new_grid_y) = 0;

    // #550: bring the stored cells up to date before they are read from outside the
    // render pass (GridPoint access, edit() views). A no-op for layers whose cells are
    // their own storage; a TerminalLayer copies what its emulator shows.
    virtual void prepareRead() {}
};

// Color layer - stores RGBA color per cell
class ColorLayer : public GridLayer {
public:
    std::vector<mcrf::Color> colors;

    // Perspective binding (#113) - binds layer to entity for automatic FOV updates
    std::weak_ptr<UIEntity> perspective_entity;
    mcrf::Color perspective_visible;
    mcrf::Color perspective_discovered;
    mcrf::Color perspective_unknown;
    bool has_perspective;

    ColorLayer(int z_index, int grid_x, int grid_y, GridData* parent);

    // Access color at position
    mcrf::Color& at(int x, int y);
    const mcrf::Color& at(int x, int y) const;

    // Fill entire layer with a color
    void fill(const mcrf::Color& color);

    // Fill a rectangular region with a color (#113)
    void fillRect(int x, int y, int width, int height, const mcrf::Color& color);

    // Draw FOV-based visibility (#113)
    // Paints cells based on current FOV state from parent grid
    void drawFOV(int source_x, int source_y, int radius,
                 TCOD_fov_algorithm_t algorithm,
                 const mcrf::Color& visible,
                 const mcrf::Color& discovered,
                 const mcrf::Color& unknown);

    // Perspective binding (#113) - bind layer to entity for automatic updates
    void applyPerspective(std::shared_ptr<UIEntity> entity,
                          const mcrf::Color& visible,
                          const mcrf::Color& discovered,
                          const mcrf::Color& unknown);

    // Update perspective - redraws based on bound entity's current position
    void updatePerspective();

    // Clear perspective binding
    void clearPerspective();

    // Render a specific chunk to its texture (called when chunk is dirty AND visible)
    void renderChunkToTexture(mcrf::render::RenderContext& ctx, int chunk_x, int chunk_y,
                              int cell_width, int cell_height) override;

    void render(mcrf::render::RenderContext& ctx,
               float left_spritepixels, float top_spritepixels,
               const ViewCells& view,
               float zoom, int cell_width, int cell_height) override;

    void resize(int new_grid_x, int new_grid_y) override;
};

// Tile layer - stores sprite index per cell with texture reference
class TileLayer : public GridLayer {
public:
    std::vector<int> tiles;  // Sprite indices (-1 = no tile)
    // Its own texture, or nullptr: it draws with its grid's, looked up when drawn
    // (#454), so changing the grid's texture restyles it.
    std::shared_ptr<PyTexture> texture;
    // The texture to draw with: its own, else its grid's (nullptr: nothing to draw).
    std::shared_ptr<PyTexture> drawTexture() const;
    // The texture the cached chunks were drawn with; a different one redraws them.
    std::weak_ptr<PyTexture> drawn_with;

    TileLayer(int z_index, int grid_x, int grid_y, GridData* parent,
              std::shared_ptr<PyTexture> texture = nullptr);

    // Access tile index at position
    int& at(int x, int y);
    int at(int x, int y) const;

    // Fill entire layer with a tile index
    void fill(int tile_index);

    // Fill a rectangular region with a tile index (#113)
    void fillRect(int x, int y, int width, int height, int tile_index);

    // Render a specific chunk to its texture (called when chunk is dirty AND visible)
    void renderChunkToTexture(mcrf::render::RenderContext& ctx, int chunk_x, int chunk_y,
                              int cell_width, int cell_height) override;

    void render(mcrf::render::RenderContext& ctx,
               float left_spritepixels, float top_spritepixels,
               const ViewCells& view,
               float zoom, int cell_width, int cell_height) override;

    void resize(int new_grid_x, int new_grid_y) override;
};

// Python wrapper types
typedef struct {
    PyObject_HEAD
    std::shared_ptr<GridLayer> data;
    std::weak_ptr<GridData> grid;    // Parent grid reference (#651: not an owner)
} PyGridLayerObject;

typedef struct {
    PyObject_HEAD
    std::shared_ptr<ColorLayer> data;
    // #651: the grid that holds the layer, not an owner of it (as UIEntity's grid, #437): the
    // grid owns the layer and pins this wrapper, so a strong reference back would be a cycle
    // no owner could report. Expires with the grid; data->parent_grid is the truth.
    std::weak_ptr<GridData> grid;
    PyObject* weakreflist;  // #430: needed for the wrapper cache
} PyColorLayerObject;

typedef struct {
    PyObject_HEAD
    std::shared_ptr<TileLayer> data;
    std::weak_ptr<GridData> grid;   // #651: not an owner (see PyColorLayerObject)
    PyObject* weakreflist;  // #430: needed for the wrapper cache
} PyTileLayerObject;

// #335 - context manager returned by ColorLayer.edit()/TileLayer.edit().
// Supports the buffer protocol (zero-copy numpy/memoryview view of the layer's
// dense data) and __enter__/__exit__; __exit__ conservatively invalidates the
// whole layer via markDirty() (#328). Not directly instantiable from Python.
typedef struct {
    PyObject_HEAD
    std::shared_ptr<GridLayer> layer;
    PyObject* layer_pyobj;   // strong ref keeping the layer's Python wrapper alive
    Py_ssize_t shape[3];
    Py_ssize_t strides[3];
    bool active;
} PyLayerEditObject;

// Python API classes
class PyGridLayerAPI {
public:
    // #430: the ColorLayer/TileLayer wrapper for `layer` (dispatching on its type),
    // keyed on GridLayer::serial_number: the live wrapper -- e.g. the object the user
    // constructed -- if one exists, else a new registered one. `grid` is the GridData
    // that holds the layer; the wrapper's grid reference is set to it. New reference,
    // or nullptr with an error set.
    static PyObject* pyobject_for(const std::shared_ptr<GridLayer>& layer,
                                  const std::shared_ptr<GridData>& grid);

    // ColorLayer methods
    static int ColorLayer_init(PyColorLayerObject* self, PyObject* args, PyObject* kwds);
    static PyObject* ColorLayer_at(PyColorLayerObject* self, PyObject* args, PyObject* kwds);
    static PyObject* ColorLayer_set(PyColorLayerObject* self, PyObject* args);
    static PyObject* ColorLayer_fill(PyColorLayerObject* self, PyObject* args);
    static PyObject* ColorLayer_fill_rect(PyColorLayerObject* self, PyObject* args, PyObject* kwds);
    static PyObject* ColorLayer_draw_fov(PyColorLayerObject* self, PyObject* args, PyObject* kwds);
    static PyObject* ColorLayer_apply_perspective(PyColorLayerObject* self, PyObject* args, PyObject* kwds);
    static PyObject* ColorLayer_update_perspective(PyColorLayerObject* self, PyObject* args);
    static PyObject* ColorLayer_clear_perspective(PyColorLayerObject* self, PyObject* args);
    static PyObject* ColorLayer_apply_hmap_threshold(PyColorLayerObject* self, PyObject* args, PyObject* kwds);
    static PyObject* ColorLayer_apply_gradient(PyColorLayerObject* self, PyObject* args, PyObject* kwds);
    static PyObject* ColorLayer_apply_ranges(PyColorLayerObject* self, PyObject* args);
    static PyObject* ColorLayer_get_z_index(PyColorLayerObject* self, void* closure);
    static int ColorLayer_set_z_index(PyColorLayerObject* self, PyObject* value, void* closure);
    static PyObject* ColorLayer_get_visible(PyColorLayerObject* self, void* closure);
    static int ColorLayer_set_visible(PyColorLayerObject* self, PyObject* value, void* closure);
    static PyObject* ColorLayer_get_grid_size(PyColorLayerObject* self, void* closure);
    static PyObject* ColorLayer_get_name(PyColorLayerObject* self, void* closure);
    static PyObject* ColorLayer_get_grid(PyColorLayerObject* self, void* closure);
    static int ColorLayer_set_grid(PyColorLayerObject* self, PyObject* value, void* closure);
    static PyObject* ColorLayer_repr(PyColorLayerObject* self);

    // Subscript protocol: layer[x, y] / layer[x, y] = value
    static PyObject* ColorLayer_subscript(PyColorLayerObject* self, PyObject* key);
    static int ColorLayer_subscript_assign(PyColorLayerObject* self, PyObject* key, PyObject* value);
    static PyMappingMethods ColorLayer_mapping_methods;

    // TileLayer methods
    static int TileLayer_init(PyTileLayerObject* self, PyObject* args, PyObject* kwds);
    static PyObject* TileLayer_at(PyTileLayerObject* self, PyObject* args, PyObject* kwds);
    static PyObject* TileLayer_set(PyTileLayerObject* self, PyObject* args);
    static PyObject* TileLayer_fill(PyTileLayerObject* self, PyObject* args);
    static PyObject* TileLayer_fill_rect(PyTileLayerObject* self, PyObject* args, PyObject* kwds);
    static PyObject* TileLayer_apply_threshold(PyTileLayerObject* self, PyObject* args, PyObject* kwds);
    static PyObject* TileLayer_apply_ranges(PyTileLayerObject* self, PyObject* args);
    // #550: the bodies, without the TerminalLayer dispatch (TerminalLayer's apply_* run them
    // against a scratch copy of its tiles)
    static PyObject* TileLayer_apply_threshold_impl(PyTileLayerObject* self, PyObject* args, PyObject* kwds);
    static PyObject* TileLayer_apply_ranges_impl(PyTileLayerObject* self, PyObject* args);
    static PyObject* TileLayer_get_z_index(PyTileLayerObject* self, void* closure);
    static int TileLayer_set_z_index(PyTileLayerObject* self, PyObject* value, void* closure);
    static PyObject* TileLayer_get_visible(PyTileLayerObject* self, void* closure);
    static int TileLayer_set_visible(PyTileLayerObject* self, PyObject* value, void* closure);
    static PyObject* TileLayer_get_texture(PyTileLayerObject* self, void* closure);
    static int TileLayer_set_texture(PyTileLayerObject* self, PyObject* value, void* closure);
    static PyObject* TileLayer_get_grid_size(PyTileLayerObject* self, void* closure);
    static PyObject* TileLayer_get_name(PyTileLayerObject* self, void* closure);
    static PyObject* TileLayer_get_grid(PyTileLayerObject* self, void* closure);
    static int TileLayer_set_grid(PyTileLayerObject* self, PyObject* value, void* closure);
    static PyObject* TileLayer_repr(PyTileLayerObject* self);

    // Subscript protocol: layer[x, y] / layer[x, y] = value
    static PyObject* TileLayer_subscript(PyTileLayerObject* self, PyObject* key);
    static int TileLayer_subscript_assign(PyTileLayerObject* self, PyObject* key, PyObject* value);
    static PyMappingMethods TileLayer_mapping_methods;

    // #335 - layer.edit() context manager: zero-copy writable numpy/memoryview
    // view of layer data; __exit__ conservatively invalidates (markDirty()).
    static PyObject* ColorLayer_edit(PyColorLayerObject* self, PyObject* Py_UNUSED(args));
    static PyObject* TileLayer_edit(PyTileLayerObject* self, PyObject* Py_UNUSED(args));
    static PyObject* LayerEdit_enter(PyObject* self, PyObject* Py_UNUSED(args));
    static PyObject* LayerEdit_exit(PyObject* self, PyObject* args);
    static int LayerEdit_getbuffer(PyObject* exporter, Py_buffer* view, int flags);
    static void LayerEdit_dealloc(PyObject* self);
    static PyMethodDef LayerEdit_methods[];
    static PyBufferProcs LayerEdit_as_buffer;

    // Method and getset arrays
    static PyMethodDef ColorLayer_methods[];
    static PyGetSetDef ColorLayer_getsetters[];
    static PyMethodDef TileLayer_methods[];
    static PyGetSetDef TileLayer_getsetters[];
};

namespace mcrfpydef {
    // ColorLayer type
    inline PyTypeObject PyColorLayerType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.ColorLayer",
        .tp_basicsize = sizeof(PyColorLayerObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)[](PyObject* self) {
            PyColorLayerObject* obj = (PyColorLayerObject*)self;
            if (obj->weakreflist) PyObject_ClearWeakRefs(self);
            // Members were placement-new'd in tp_new / pyobject_for.
            using LayerPtr = std::shared_ptr<ColorLayer>;
            using GridPtr = std::weak_ptr<GridData>;
            obj->data.~LayerPtr();
            obj->grid.~GridPtr();
            Py_TYPE(self)->tp_free(self);
        },
        .tp_repr = (reprfunc)PyGridLayerAPI::ColorLayer_repr,
        .tp_as_mapping = &PyGridLayerAPI::ColorLayer_mapping_methods,  // layer[x, y]
        .tp_flags = Py_TPFLAGS_DEFAULT,
        .tp_doc = PyDoc_STR("ColorLayer(name=None, z_index=-1, grid_size=None, grid=None)\n\n"
                           "A grid layer that stores RGBA colors per cell for background/overlay effects.\n\n"
                           "ColorLayers can be created standalone and attached to a Grid via add_layer()\n"
                           "or passed to the Grid constructor's layers parameter. Layers with size (0, 0)\n"
                           "automatically resize to match the Grid when attached.\n\n"
                           "Args:\n"
                           "    name (str): Layer name for Grid.layer(name) lookup. Default: None\n"
                           "    z_index (int): Render order relative to entities. Negative values render\n"
                           "        below entities (as backgrounds), positive values render above entities\n"
                           "        (as overlays). Default: -1 (background)\n"
                           "    grid_size (tuple): Dimensions as (width, height). If None or (0, 0), the\n"
                           "        layer will auto-resize when attached to a Grid. Default: None\n"
                           "    grid (Grid): If given, the layer is attached to it as if by grid.add_layer(layer)\n"
                           "        at construction (a mcrfpy.Grid, else TypeError). Default: None\n\n"
                           "Attributes:\n"
                           "    z_index (int): Layer z-order relative to entities (read/write)\n"
                           "    name (str): Layer name for lookup (read-only)\n"
                           "    visible (bool): Whether layer is rendered (read/write)\n"
                           "    offset (Vector): Where the layer is drawn, in grid cells (read/write, animatable)\n"
                           "    grid_size (tuple): Layer dimensions as (width, height) (read-only)\n"
                           "    grid (Grid): Parent Grid or None. Setting manages layer association.\n\n"
                           "Methods:\n"
                           "    at(pos) -> Color: Get the color at cell position pos (a tuple/Vector, or at(x, y))\n"
                           "    set(pos, color): Set the color at cell position pos\n"
                           "    fill(color): Fill the entire layer with a single color\n"
                           "    animate('offset', target, duration, ...): Animate the offset (as Frame.animate)\n"
                           "    layer[x, y] -> Color: Get the color at cell (x, y); layer[x, y] = color sets it\n"
                           "        (key must be a 2-tuple of ints)\n"
                           "    fill_rect((x, y), (w, h), color): Fill the rectangle at (x, y) of size (w, h) with a color.\n"
                           "        pos and size may each be a tuple, list or Vector\n"
                           "    edit(): Context manager yielding a writable (height, width, 4) uint8 view\n"
                           "    draw_fov(source, radius=None, fov=None, visible=None, discovered=None, unknown=None):\n"
                           "        Draw FOV-based visibility colors\n"
                           "    apply_perspective(entity, visible=None, discovered=None, unknown=None): Bind layer\n"
                           "        to entity for automatic FOV updates\n"
                           "    update_perspective(): Redraw FOV from the bound entity's current position\n"
                           "    clear_perspective(): Remove the perspective binding\n"
                           "    apply_threshold(source, range, color) -> ColorLayer: Set color where the HeightMap\n"
                           "        value is within (min, max)\n"
                           "    apply_gradient(source, range, color_low, color_high) -> ColorLayer: Interpolate\n"
                           "        between two colors by HeightMap value within (min, max)\n"
                           "    apply_ranges(source, ranges) -> ColorLayer: Apply several ((min, max), color) or\n"
                           "        ((min, max), (color_low, color_high)) specs from a HeightMap in one pass\n\n"
                           "Example:\n"
                           "    fog = mcrfpy.ColorLayer(z_index=-1, name='fog')\n"
                           "    grid = mcrfpy.Grid(grid_size=(20, 15), layers=[fog])\n"
                           "    fog.fill(mcrfpy.Color(40, 40, 40))  # Dark gray background\n"
                           "    grid.layer('fog').set((5, 5), mcrfpy.Color(255, 0, 0, 128))\n"
                           "    fog.fill_rect((2, 2), (4, 3), mcrfpy.Color(0, 0, 255, 128))"),
        .tp_weaklistoffset = offsetof(PyColorLayerObject, weakreflist),
        .tp_methods = PyGridLayerAPI::ColorLayer_methods,
        .tp_getset = PyGridLayerAPI::ColorLayer_getsetters,
        .tp_init = (initproc)PyGridLayerAPI::ColorLayer_init,
        .tp_new = [](PyTypeObject* type, PyObject* args, PyObject* kwds) -> PyObject* {
            PyColorLayerObject* self = (PyColorLayerObject*)type->tp_alloc(type, 0);
            if (!self) return NULL;
            new (&self->data) std::shared_ptr<ColorLayer>();
            new (&self->grid) std::weak_ptr<GridData>();
            return (PyObject*)self;
        }
    };

    // TileLayer type
    inline PyTypeObject PyTileLayerType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.TileLayer",
        .tp_basicsize = sizeof(PyTileLayerObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)[](PyObject* self) {
            PyTileLayerObject* obj = (PyTileLayerObject*)self;
            if (obj->weakreflist) PyObject_ClearWeakRefs(self);
            // Members were placement-new'd in tp_new / pyobject_for.
            using LayerPtr = std::shared_ptr<TileLayer>;
            using GridPtr = std::weak_ptr<GridData>;
            obj->data.~LayerPtr();
            obj->grid.~GridPtr();
            Py_TYPE(self)->tp_free(self);
        },
        .tp_repr = (reprfunc)PyGridLayerAPI::TileLayer_repr,
        .tp_as_mapping = &PyGridLayerAPI::TileLayer_mapping_methods,  // layer[x, y]
        .tp_flags = Py_TPFLAGS_DEFAULT,
        .tp_doc = PyDoc_STR("TileLayer(name=None, z_index=-1, texture=None, grid_size=None, grid=None)\n\n"
                           "A grid layer that stores sprite indices per cell for tile-based rendering.\n\n"
                           "TileLayers can be created standalone and attached to a Grid via add_layer()\n"
                           "or passed to the Grid constructor's layers parameter. Layers with size (0, 0)\n"
                           "automatically resize to match the Grid when attached.\n\n"
                           "Args:\n"
                           "    name (str): Layer name for Grid.layer(name) lookup. Default: None\n"
                           "    z_index (int): Render order relative to entities. Negative values render\n"
                           "        below entities (as backgrounds), positive values render above entities\n"
                           "        (as overlays). Default: -1 (background)\n"
                           "    texture (Texture): Sprite atlas containing tile images. Default: None,\n"
                           "        drawing with the grid's texture (looked up when drawn, so changing\n"
                           "        the grid's texture restyles this layer).\n"
                           "    grid_size (tuple): Dimensions as (width, height). If None or (0, 0), the\n"
                           "        layer will auto-resize when attached to a Grid. Default: None\n"
                           "    grid (Grid): If given, the layer is attached to it as if by grid.add_layer(layer)\n"
                           "        at construction (a mcrfpy.Grid, else TypeError). Default: None\n\n"
                           "Attributes:\n"
                           "    z_index (int): Layer z-order relative to entities (read/write)\n"
                           "    name (str): Layer name for lookup (read-only)\n"
                           "    visible (bool): Whether layer is rendered (read/write)\n"
                           "    offset (Vector): Where the layer is drawn, in grid cells (read/write, animatable)\n"
                           "    texture (Texture | None): Its own atlas; None draws with the grid's\n"
                           "    grid_size (tuple): Layer dimensions as (width, height) (read-only)\n"
                           "    grid (Grid): Parent Grid or None. Setting manages layer association.\n\n"
                           "Methods:\n"
                           "    at(pos) -> int: Get the tile index at cell position pos (a tuple/Vector, or at(x, y))\n"
                           "    set(pos, index): Set the tile index at cell position pos\n"
                           "    fill(index): Fill the entire layer with a single tile index\n"
                           "    animate('offset', target, duration, ...): Animate the offset (as Frame.animate)\n"
                           "    layer[x, y] -> int: Get the tile index at cell (x, y); layer[x, y] = index sets it\n"
                           "        (key must be a 2-tuple of ints)\n"
                           "    fill_rect((x, y), (w, h), index): Fill the rectangle at (x, y) of size (w, h) with a\n"
                           "        tile index. pos and size may each be a tuple, list or Vector\n"
                           "    edit(): Context manager yielding a writable (height, width) int32 view of the tile indices\n"
                           "    apply_threshold(source, range, tile) -> TileLayer: Set a tile where the HeightMap\n"
                           "        value is within (min, max)\n"
                           "    apply_ranges(source, ranges) -> TileLayer: Apply several ((min, max), tile_index)\n"
                           "        specs from a HeightMap in one pass\n\n"
                           "Tile Index Values:\n"
                           "    -1: No tile (transparent/empty cell)\n"
                           "    0+: Index into the texture's sprite atlas (row-major order)\n\n"
                           "Example:\n"
                           "    terrain = mcrfpy.TileLayer(z_index=-2, name='terrain', texture=mcrfpy.default_texture)\n"
                           "    grid = mcrfpy.Grid(grid_size=(20, 15), layers=[terrain])\n"
                           "    terrain.fill(0)  # Fill with tile index 0\n"
                           "    grid.layer('terrain').set((5, 5), 42)  # Place tile 42 at (5, 5)\n"
                           "    terrain.fill_rect((2, 2), (4, 3), 7)  # 4x3 block of tile 7 from (2, 2)"),
        .tp_weaklistoffset = offsetof(PyTileLayerObject, weakreflist),
        .tp_methods = PyGridLayerAPI::TileLayer_methods,
        .tp_getset = PyGridLayerAPI::TileLayer_getsetters,
        .tp_init = (initproc)PyGridLayerAPI::TileLayer_init,
        .tp_new = [](PyTypeObject* type, PyObject* args, PyObject* kwds) -> PyObject* {
            PyTileLayerObject* self = (PyTileLayerObject*)type->tp_alloc(type, 0);
            if (!self) return NULL;
            new (&self->data) std::shared_ptr<TileLayer>();
            new (&self->grid) std::weak_ptr<GridData>();
            return (PyObject*)self;
        }
    };

    // #335 - layer.edit() context manager / buffer exporter
    inline PyTypeObject PyLayerEditType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy._LayerEdit",
        .tp_basicsize = sizeof(PyLayerEditObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)PyGridLayerAPI::LayerEdit_dealloc,
        .tp_as_buffer = &PyGridLayerAPI::LayerEdit_as_buffer,
        .tp_flags = Py_TPFLAGS_DEFAULT,
        .tp_doc = PyDoc_STR(
            "Context manager returned by ColorLayer.edit() / TileLayer.edit().\n\n"
            "Use `with layer.edit() as view:` to obtain a zero-copy, writable\n"
            "numpy/memoryview of the layer's data (ColorLayer -> (h, w, 4) uint8;\n"
            "TileLayer -> (h, w) int32). On exit the whole layer is invalidated so\n"
            "the change is re-rendered. Not directly instantiable."
        ),
        .tp_methods = PyGridLayerAPI::LayerEdit_methods,
        .tp_new = NULL,  // internal only
    };
}
