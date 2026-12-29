#pragma once
#include "ChildZ.h"
// UIGridView.h - Rendering view for GridData (#252)
//
// GridView is a UIDrawable that renders a GridData object. Multiple GridViews
// can reference the same GridData for split-screen, minimap, etc.
// GridView holds rendering state (camera, zoom, perspective) independently.

#include "Common.h"
#include "Python.h"
#include "McRFPy_Doc.h"
#include "structmember.h"
#include "UIDrawable.h"
#include "Display.h"
#include "UIBase.h"
#include "render/Geometry.h"   // #755 S3
#include "GridData.h"
#include "PyTexture.h"
#include "PyColor.h"
#include "PyVector.h"
#include "PyCallable.h"
#include "PyDrawable.h"

// Forward declarations
class UIGrid;
class UIGridView;

// Python object struct (UIGridView forward-declared above)
typedef struct {
    PyObject_HEAD
    std::shared_ptr<UIGridView> data;
    PyObject* weakreflist;
} PyUIGridViewObject;

class UIGridView : public UIDrawable
{
public:
    UIGridView();
    ~UIGridView();

    void render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx) override final;
    PyObjectsEnum derived_type() override final;
    std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>> inputChildren() override;  // #730
    mcrf::InputResult onInput(const mcrf::InputEvent& ev) override;                   // #730

    // Geometry (#692): local (0, 0) is the box's top-left; children live in grid-world pixels
    mcrf::FloatRect localBounds() const override;
    mcrf::FloatRect layoutBounds() const override;
    mcrf::Vector2f localToChildren(mcrf::Vector2f local) const override { return localToGridWorld(local); }
    mcrf::Vector2f childrenToLocal(mcrf::Vector2f gw) const override { return gridWorldToLocal(gw); }
    bool clipsChildren() const override { return true; }
    bool childrenSpaceIsTranslation() const override { return zoom == 1.0f && camera_rotation == 0.0f; }   // #812
    void move(float dx, float dy) override;
    void resize(float w, float h) override;
    // resize() without clearing size_follows_map
    void applySize(float w, float h);
    void onPositionChanged() override;   // #355: keep box in sync with position
    int traverseOwned(visitproc visit, void* arg) override;  // #441
    void clearOwned() override;

    // The grid data this view renders
    std::shared_ptr<GridData> grid_data;

    // #348 - Persistent wrapper for the internal UIGrid, so that repeated
    // attribute delegation (grid.at(), grid.entities, etc.) reuses one Python
    // object instead of allocating a throwaway wrapper + weakref per access.
    // The view owns one strong ref for its lifetime; released in ~UIGridView.
    // No ownership cycle: this wrapper aliases the UIGrid control block, which
    // is a different object/control block than the view's own PyObject.
    PyObject* cached_grid_wrapper = nullptr;

    // =====================================================================
    // #364 - Overlay children (speech bubbles, markers, range indicators).
    // Owned by the VIEW, not GridData: a child is an annotation drawn over the
    // map through THIS camera, not world content. Two views over one GridData
    // therefore have independent children (a minimap does not want the main
    // view's speech bubbles) while sharing every entity.
    //
    // Positions are in GRID-WORLD PIXEL coordinates (#360) -- not view-local,
    // not screen -- so panning the camera does not move a child's logical
    // position. The view's camera maps them to screen at render/hit-test time.
    // =====================================================================
    std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>> children;
    ChildZ children_z;   // #552: highest z_index in children
    bool children_need_sort = true;

    // Rendering state (independent per view).
    // #454 (R3): the view's own texture and cell size, or none (inherit). `texture` and
    // `cell_size` in Python are the GridData's; these are `view_texture` / `view_cell_size`.
    //   - Anything drawn here with no texture of its own uses view_texture, else the data's.
    //   - The view draws at its RENDER cell size (cellSize()): view_cell_size, else
    //     view_texture's sprite size, else the data's cell size. The camera, the default
    //     size and hit testing are in these pixels; the data keeps calculating in its own.
    std::shared_ptr<PyTexture> view_texture;
    std::optional<mcrf::Vector2i> view_cell_size;
    // #454: the (view_texture, data texture) pair last warned about, so a conflict warns once.
    std::weak_ptr<PyTexture> warned_view_tex, warned_data_tex;
    mcrf::render::RectShape box;   // #755 S3: placement and size (never drawn)
    float center_x = 0, center_y = 0, zoom = 1.0f;
    float camera_rotation = 0.0f;
    mcrf::Color fill_color{8, 8, 8, 255};

    // Perspective (per-view)
    std::weak_ptr<UIEntity> perspective_entity;
    bool perspective_enabled = false;

    // =====================================================================
    // #355 - Cell input. Owned by the VIEW, not GridData: two views over one
    // GridData must each track their own hover cell (a shared hovered_cell
    // would ping-pong exit/enter between views), and the subclass-dispatch
    // path must resolve against the VIEW's serial_number, because the public
    // subclassable type (mcrfpy.Grid) IS UIGridView.
    // =====================================================================
    std::unique_ptr<PyCellHoverCallable> on_cell_enter_callable;
    std::unique_ptr<PyCellHoverCallable> on_cell_exit_callable;
    std::unique_ptr<PyClickCallable>     on_cell_click_callable;
    std::optional<mcrf::Vector2i> hovered_cell;       // Python-visible (read-only)

    mcrf::InputResult fireCellClick(mcrf::Vector2i cell, const mcrf::InputEvent& ev);
    bool fireCellEnter(mcrf::Vector2i cell);
    bool fireCellExit(mcrf::Vector2i cell);

    // #730: clicks when on_click or a cell-click handler exists; hover when a view or cell hover
    // handler does (property or subclass method, UIDrawable::pythonHandlers). Hover is tracked
    // natively (hovered_cell) whenever there is grid data, without making the view a target.
    unsigned inputInterest() const override;
    unsigned inputTracks() const override { return grid_data ? mcrf::kHoverKinds : 0u; }

    // #730 (plan 3.4): the one place hovered_cell changes. It is assigned first, then the old
    // cell's on_cell_exit and the new cell's on_cell_enter fire (row 18).
    void setHoveredCell(std::optional<mcrf::Vector2i> cell);
    GridData* asGridData() override { return grid_data.get(); }

    // Cell math. local_point is relative to the widget's top-left.
    mcrf::Vector2f localToGridWorld(mcrf::Vector2f local_point) const;
    mcrf::Vector2f gridWorldToLocal(mcrf::Vector2f world) const;   // #730: its exact inverse
    std::optional<mcrf::Vector2i> cellAtLocal(mcrf::Vector2f local_point) const;

    // #351 - clean-state render early-out cache. These record the inputs the
    // current RenderTexture was rasterized from; render() re-blits the cached
    // texture instead of clear+redraw when none changed. Camera params are
    // view-local (compared directly); grid content changes bump
    // GridData::content_generation. Perspective overlays and grid children are
    // dynamic sources not tracked precisely yet (#352) -> conservative full render.
    bool has_rendered_once = false;
    uint64_t last_content_gen = 0;
    float last_center_x = 0.f, last_center_y = 0.f, last_zoom = 0.f, last_camera_rotation = 0.f;
    mcrf::Vector2f last_box_size{-1.f, -1.f};
    mcrf::Color last_fill_color{0, 0, 0, 0};
    mcrf::Vector2u last_render_tex_size{0, 0};
    bool last_perspective_enabled = false;  // #355: fog baked into the cached raster

    // Render targets (#755 S5: device targets, created by the first draw that needs them).
    // renderTextureSize is the raster's size (the game resolution, capped), recorded by
    // ensureRenderTextureSize(); the target is (re)made at that size when drawn.
    mcrf::render::Sprite output;
    mcrf::render::Target renderTexture;
    mcrf::Vector2u renderTextureSize{1, 1};
    void ensureRenderTextureSize();
    void drawOutput(mcrf::render::RenderContext& ctx, mcrf::Vector2f offset);  // #563: the one composite, at opacity
    mcrf::render::Target rotationTexture;  // #338 - lazy: only rotating grids allocate it
    unsigned int rotationTextureSize = 0;

    // Property system for animations
    bool checkFloatTarget(const std::string& name, float final_value) const override;  // the camera invariant (#558)
    bool checkVec2Target(const std::string& name, const mcrf::Vector2f& final_value) const override;
    bool checkSize(mcrf::Vector2f s) const override;  // the camera invariant (#558)
    // false with a Python error set if changing the cell size from `old` to `now` would violate it
    bool checkCellSize(mcrf::Vector2i old, mcrf::Vector2i now) const;
    bool setProperty(const std::string& name, float value) override;
    bool setProperty(const std::string& name, const mcrf::Vector2f& value) override;
    bool setProperty(const std::string& name, const mcrf::Color& value) override;
    bool getProperty(const std::string& name, float& value) const override;
    bool getProperty(const std::string& name, mcrf::Vector2f& value) const override;
    bool getProperty(const std::string& name, mcrf::Color& value) const override;
    bool hasProperty(const std::string& name) const override;
    unsigned sharedProperties() const override { return UIDrawable::sharedProperties() | SHARED_SIZE; }
    using UIDrawable::setProperty;
    using UIDrawable::getProperty;

    // Camera positioning
    void center_camera();
    void center_camera(float tile_x, float tile_y);

    // #355: no screenToCell() -- hover/click both arrive in parent-local space and
    // go through cellAtLocal(). A global-coords helper would be a second, wrong
    // coordinate path for grids nested inside frames/grids.
    mcrf::Vector2f getEffectiveCellSize() const;
    // The RENDER cell size (#454): view_cell_size, else view_texture's sprite size, else the
    // data's cell size (1x1 with no data).
    mcrf::Vector2i cellSize() const;
    // The render cell size this view would have if its data's cell size were `data_cell`.
    mcrf::Vector2i renderCellSizeFor(mcrf::Vector2i data_cell) const;
    // The texture inheriting layers and entities draw with here: view_texture, else the data's.
    std::shared_ptr<PyTexture> inheritedTexture() const;
    // #453/#454: the render cell size moved from `old` to `now`. The camera keeps looking
    // at the same cells, and a view still the size of the whole map stays that size.
    void onCellSizeChanged(mcrf::Vector2i old, mcrf::Vector2i now);
    // #454: the conflict warning (view_texture vs the data's texture), once per pair. False
    // with a Python error set if the warning was raised as an exception.
    bool warnTextureConflict();
    // #453: set at construction when no size / center was given, cleared by any
    // assignment to them. While set, a cell-size change recomputes them (the whole
    // map at 1:1; cell (0, 0) at the top left) instead of keeping the old pixels.
    bool size_follows_map = false;
    bool camera_is_default = false;
    void applyDefaultCamera();  // cell (0,0) at the widget top-left for the current zoom/size

    // ---- C++ construction (#730, audit A5) ------------------------------------------------
    // What the Python initializer and the grid_data setter do, for engine code that builds a
    // view with no Python object (a native widget's private grid):
    //   auto view = std::make_shared<UIGridView>();
    //   UIGridView::bind(view, data);        // the map it draws
    //   view->sizeToMap();                   // or resize(w, h)
    //   view->setDefaultCamera();            // cell (0, 0) at the top left (#169), following zoom (#530)
    //   view->ensureRenderTextureSize();
    // bind() moves the view from its old map's view registry (#359) to `data`'s (null: none), so
    // the map's invalidation reaches this view and its ancestors (#427/#446). It drops a cached
    // internal-Grid wrapper only if one exists (it never creates a Python object).
    static void bind(const std::shared_ptr<UIGridView>& view, std::shared_ptr<GridData> data);
    // Show the whole map at the render cell size, and keep showing it when that changes (#453).
    void sizeToMap();
    // Cell (0, 0) at the top left for the current size and zoom, kept so by later size/zoom
    // changes until the camera is set explicitly (#169, #530, #532).
    void setDefaultCamera();

    // =========================================================================
    // Python API
    // =========================================================================
    static int init(PyUIGridViewObject* self, PyObject* args, PyObject* kwds);
    // #361: one init() for both modes -- Grid(grid_size=...) creates its own
    // GridData, Grid(grid=data) attaches to an existing one.
    static PyObject* repr(PyUIGridViewObject* self);

    // #252 - Attribute delegation to underlying Grid
    static PyObject* getattro(PyObject* self, PyObject* name);
    static int setattro(PyObject* self, PyObject* name, PyObject* value);

    // Helper: get the underlying Grid as a Python object (borrowed-like via cache)
    static PyObject* get_grid_pyobj(PyUIGridViewObject* self);

    static PyObject* get_grid(PyUIGridViewObject* self, void* closure);
    static PyObject* get_texture(PyUIGridViewObject* self, void* closure);
    static int set_texture(PyUIGridViewObject* self, PyObject* value, void* closure);
    // #602: the GridData's cell_size, as a real property (it used to work only by delegation)
    static PyObject* get_cell_size(PyUIGridViewObject* self, void* closure);
    static int set_cell_size(PyUIGridViewObject* self, PyObject* value, void* closure);
    // #454 (R3): the view-level overrides
    static PyObject* get_view_texture(PyUIGridViewObject* self, void* closure);
    static int set_view_texture(PyUIGridViewObject* self, PyObject* value, void* closure);
    static PyObject* get_view_cell_size(PyUIGridViewObject* self, void* closure);
    static int set_view_cell_size(PyUIGridViewObject* self, PyObject* value, void* closure);
    static PyObject* get_render_cell_size(PyUIGridViewObject* self, void* closure);
    // Apply a new view_texture / view_cell_size, checking the camera invariant first (#558).
    int applyViewOverrides(std::shared_ptr<PyTexture> tex, std::optional<mcrf::Vector2i> cell);
    static int set_grid(PyUIGridViewObject* self, PyObject* value, void* closure);
    static PyObject* get_center(PyUIGridViewObject* self, void* closure);
    static int set_center(PyUIGridViewObject* self, PyObject* value, void* closure);
    static PyObject* get_zoom(PyUIGridViewObject* self, void* closure);
    static int set_zoom(PyUIGridViewObject* self, PyObject* value, void* closure);
    // #361 - `size` and `center_camera()` used to delegate to the internal UIGrid's
    // ghost camera, making them silent no-ops on the widget being rendered.
    static PyObject* get_size(PyUIGridViewObject* self, void* closure);
    static int set_size(PyUIGridViewObject* self, PyObject* value, void* closure);
    static PyObject* py_center_camera(PyUIGridViewObject* self, PyObject* args);
    static PyObject* get_fill_color(PyUIGridViewObject* self, void* closure);
    static int set_fill_color(PyUIGridViewObject* self, PyObject* value, void* closure);
    static PyObject* get_float_member_gv(PyUIGridViewObject* self, void* closure);
    static int set_float_member_gv(PyUIGridViewObject* self, PyObject* value, void* closure);

    // #364 - overlay children (moved from GridData)
    static PyObject* get_children(PyUIGridViewObject* self, void* closure);

    // #355 - cell callback properties (moved from UIGrid)
    static PyObject* get_on_cell_enter(PyUIGridViewObject* self, void* closure);
    static int set_on_cell_enter(PyUIGridViewObject* self, PyObject* value, void* closure);
    static PyObject* get_on_cell_exit(PyUIGridViewObject* self, void* closure);
    static int set_on_cell_exit(PyUIGridViewObject* self, PyObject* value, void* closure);
    static PyObject* get_on_cell_click(PyUIGridViewObject* self, void* closure);
    static int set_on_cell_click(PyUIGridViewObject* self, PyObject* value, void* closure);
    static PyObject* get_hovered_cell(PyUIGridViewObject* self, void* closure);

    // #355 - perspective properties (moved from UIGrid: the view renders the overlay)
    static PyObject* get_perspective(PyUIGridViewObject* self, void* closure);
    static int set_perspective(PyUIGridViewObject* self, PyObject* value, void* closure);
    static PyObject* get_perspective_enabled(PyUIGridViewObject* self, void* closure);
    static int set_perspective_enabled(PyUIGridViewObject* self, PyObject* value, void* closure);

    static PyMethodDef methods[];
    static PyGetSetDef getsetters[];

    // Subscript protocol: grid[x, y] (delegates to underlying GridData).
    // Setitem raises TypeError (GridPoints are views).
    static PyObject* subscript(PyUIGridViewObject* self, PyObject* key);
    static int subscript_assign(PyUIGridViewObject* self, PyObject* key, PyObject* value);
    static PyMappingMethods mpmethods;
};

// Forward declaration of methods array
extern PyMethodDef UIGridView_all_methods[];

namespace mcrfpydef {
    // #252: GridView is the primary user-facing type. "mcrfpy.Grid" is an alias.
    // Grid() auto-creates a GridData (UIGrid internally); GridView(grid=...) wraps existing data.
    // Attribute access delegates to underlying Grid for data properties/methods.
    inline PyTypeObject PyUIGridViewType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        // #361: the canonical name is GridView -- it IS the camera/widget. "Grid"
        // is bound to this same type object as an alias (see McRFPy_API.cpp).
        .tp_name = "mcrfpy.GridView",
        .tp_basicsize = sizeof(PyUIGridViewObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)[](PyObject* self)
        {
            PyUIGridViewObject* obj = (PyUIGridViewObject*)self;
            PyObject_GC_UnTrack(self);
            if (obj->weakreflist != NULL) {
                PyObject_ClearWeakRefs(self);
            }
            // #359: Unregister from the GridData's view list before releasing
            // grid_data -- but only when this wrapper is the LAST owner of the
            // view (#251 pattern, mirrors PyGridDataType). An ungated unregister
            // would sever the back-reference whenever ANY Python wrapper was
            // GC'd while the C++ view lived on (e.g. held by scene.children),
            // breaking entity.grid -> Grid identity and the #313 data-layer
            // dirty notifications. unregisterView matches by identity, so it's
            // harmless (a no-op) if this view was never registered.
            if (obj->data && obj->data->grid_data && obj->data.use_count() <= 1) {
                obj->data->grid_data->unregisterView(obj->data.get());
            }
            obj->data.reset();
            Py_TYPE(self)->tp_free(self);
        },
        .tp_repr = (reprfunc)UIGridView::repr,
        .tp_as_mapping = &UIGridView::mpmethods,  // grid[x, y] (delegates to GridData)
        .tp_getattro = UIGridView::getattro,  // #252: attribute delegation to Grid
        .tp_setattro = UIGridView::setattro,   // #252: attribute delegation to Grid
        .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE | Py_TPFLAGS_HAVE_GC,
        .tp_doc = PyDoc_STR(
            "Grid(pos=None, size=None, grid_size=None, texture=None, **kwargs)\n\n"
            "A grid-based UI element for tile-based rendering and entity management.\n"
            "Creates and owns grid data (cells, entities, layers) with an integrated\n"
            "rendering view (camera, zoom, perspective).\n\n"
            "Can also be constructed as a view of existing grid data:\n"
            "    Grid(grid=existing_grid, pos=..., size=...)\n\n"
            "Args:\n"
            "    pos (tuple): Position as (x, y). Default: (0, 0)\n"
            "    size (tuple): Size as (w, h). Default: the whole map at 1:1 (grid_size x\n"
            "        cell_size), following the cell size if it changes.\n"
            "    grid_size (tuple): Grid dimensions as (grid_w, grid_h). Default: (2, 2)\n"
            "    texture (Texture): Tile texture atlas; cell_size follows its sprite size\n"
            "        (also when texture is set later) unless cell_size is assigned.\n"
            "        Default: None -- assigned mcrfpy.default_texture (with a\n"
            "        TextureWarning) when the grid is first drawn.\n\n"
            "Keyword Args:\n"
            "    grid (Grid): Existing Grid to view (creates view of shared data).\n"
            "    fill_color (Color): Background fill color.\n"
            "    on_click (callable): Click event handler.\n"
            "    center_x, center_y (float): Camera center coordinates.\n"
            "    zoom (float): Zoom level. Default: 1.0\n"
            "    visible (bool): Visibility. Default: True\n"
            "    opacity (float): Opacity (0.0-1.0). Default: 1.0\n"
            "    z_index (int): Rendering order. Default: 0\n"
            "    name (str): Element name.\n"
            "    x, y (float): Position, when pos is not given. Default: 0\n"
            "    w, h (float): Size, when size is not given. Default: the whole map at 1:1\n"
            "    grid_w, grid_h (int): Grid dimensions, when grid_size is not given. Default: 2\n"
            "    layers (list): List of ColorLayer/TileLayer objects.\n"
            "    align (Alignment): Alignment relative to parent. Default: None\n"
            "    margin (float): Margin from parent edge when aligned. Default: 0\n"
            "    horiz_margin (float): Horizontal margin override. Default: 0 (use margin)\n"
            "    vert_margin (float): Vertical margin override. Default: 0 (use margin)\n"
            MCRF_KWARG_PARENT
            "    view_texture (Texture): This view's own texture: drawn by anything here with\n"
            "        none of its own, instead of the GridData's. Default: None (inherit).\n"
            "    view_cell_size (tuple): The cell size this view draws at. Default: None\n"
            "        (view_texture's sprite size, else the GridData's cell_size).\n"),
        // #441: only what this wrapper exclusively owns (UIDrawable::traverseWrapper).
        .tp_traverse = [](PyObject* self, visitproc visit, void* arg) -> int {
            return UIDrawable::traverseWrapper(self, ((PyUIGridViewObject*)self)->data, visit, arg);
        },
        .tp_clear = [](PyObject* self) -> int {
            return UIDrawable::clearWrapper(self, ((PyUIGridViewObject*)self)->data);
        },
        .tp_methods = UIGridView_all_methods,
        .tp_getset = UIGridView::getsetters,
        .tp_base = &mcrfpydef::PyDrawableType,
        .tp_init = (initproc)UIGridView::init,
        .tp_new = [](PyTypeObject* type, PyObject* args, PyObject* kwds) -> PyObject*
        {
            // #451: a view owns a render texture, created with it
            if (!mcrf::require_display_py("Grid()")) return NULL;
            PyUIGridViewObject* self = (PyUIGridViewObject*)type->tp_alloc(type, 0);
            if (self) {
                self->data = std::make_shared<UIGridView>();
                self->weakreflist = nullptr;
            }
            return (PyObject*)self;
        }
    };
}
