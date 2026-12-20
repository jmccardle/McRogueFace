#pragma once
// #730 (plan-730 §1.6, §11 D5/D8): mcrfpy.TreeView, a tree of rows over a mcrf::TreeModel.
//
// The view keeps view state only: the expanded keys, one selected key (D8), the hovered row, the
// first visible row (kept on the same item when rows appear above it) and the flattened list of
// visible rows, rebuilt when the model's generation or the expanded set changes. Rows are painted
// on a terminal surface (mcrf::widgets::Surface): indent, guides (│ ├ └), the expander ▸/▾, a
// check box ☐/☑, a Python-backed marker •, an icon, the label and a muted detail; a repaint
// asks the model for the visible rows only, and feeds only the rows that changed.
//
// Input (no double-click, no timing, D4): a left press on the expander toggles it, on the check box
// toggles it, elsewhere on a row selects it; a right click on a row activates it (on the release
// over the same row). Up/Down, Home/End, PageUp/PageDown move the selection; Right expands or goes
// to the first child, Left collapses or goes to the parent; keypad * expands the subtree; Enter
// activates (a falsy activation toggles the expansion); Space toggles the check box. Escape is
// never consumed. The wheel scrolls (consumed only when it moved). Python's on_click / on_key run
// first; Python's on_* callbacks take precedence over the C++ hooks.
//
// A Python TreeView shows a TreeNode tree (an owned NodeTreeModel); C++ callers may give any model
// (setModel), the scene explorer its SceneTreeModel. Nothing here creates a Python object unless a
// Python callback is set (which only a Python view can have), so the overlay can own instances.
#include "UIDrawable.h"
#include "UIBase.h"
#include "render/Geometry.h"   // #755 S3
#include "PyDrawable.h"
#include "widgets/Surface.h"
#include "widgets/TreeModel.h"
#include "widgets/WidgetCommon.h"
#include <functional>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace mcrf { struct Theme; class NodeTreeModel; class TreeNode; }

class UITreeView;
typedef struct {
    PyObject_HEAD
    std::shared_ptr<UITreeView> data;
    PyObject* weakreflist;
} PyUITreeViewObject;

class UITreeView : public UIDrawable
{
public:
    // Palette slots of the surface (no program runs there).
    static constexpr int kSelectedSlot = 16;    // tree_row_selected_bg (focused) / _unfocused
    static constexpr int kHoverSlot = 17;       // tree_row_hover_bg
    static constexpr int kExpanderSlot = 18;    // tree_expander
    static constexpr int kGuideSlot = 19;       // tree_guide
    static constexpr int kMarkerSlot = 20;      // tree_python_marker
    static constexpr int kMutedSlot = 21;       // text_muted

    UITreeView();
    ~UITreeView() override;

    // C++ construction, parts built. Throws as UITextArea::create does (the font atlas).
    static std::shared_ptr<UITreeView> create(mcrf::Vector2f size, std::shared_ptr<mcrf::TreeModel> model);
    void build(const std::shared_ptr<UITreeView>& self);

    // ---- UIDrawable --------------------------------------------------------------------
    void render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx) override;
    PyObjectsEnum derived_type() override { return PyObjectsEnum::UITREEVIEW; }
    mcrf::FloatRect localBounds() const override { return {0.f, 0.f, size_.x, size_.y}; }
    mcrf::FloatRect layoutBounds() const override { return {position.x, position.y, size_.x, size_.y}; }
    void move(float dx, float dy) override { position += {dx, dy}; }
    void resize(float w, float h) override;
    // A size the terminal cannot have (more than 65535 columns or rows) raises ValueError.
    bool checkSize(mcrf::Vector2f s) const override;
    bool checkFloatTarget(const std::string& name, float final_value) const override;
    unsigned sharedProperties() const override {
        return SHARED_POSITION | SHARED_SIZE | SHARED_OPACITY | SHARED_Z_INDEX;
    }
    unsigned inputInterest() const override;
    mcrf::InputResult onInput(const mcrf::InputEvent& ev) override;
    int traverseOwned(visitproc visit, void* arg) override;
    void clearOwned() override;

    // ---- model ---------------------------------------------------------------------------
    // Any model (resets the view state). A Python view's is a NodeTreeModel (nodeModel()).
    void setModel(std::shared_ptr<mcrf::TreeModel> model);
    mcrf::TreeModel* model() const { return model_.get(); }
    mcrf::NodeTreeModel* nodeModel() const { return node_model_; }

    // ---- theme ---------------------------------------------------------------------------
    std::shared_ptr<mcrf::Theme> own_theme;
    mcrf::widgets::FontChoice font_choice;
    const mcrf::Theme& theme() const;
    void fontChanged();
    void restyle();                            // throws as create() does

    // ---- view state ----------------------------------------------------------------------
    int indent() const { return indent_; }
    void setIndent(int cells);                 // >= 1
    bool guides() const { return guides_; }
    void setGuides(bool on);
    bool focused() const { return focused_; }
    // The selection is the view's own state, a set of keys (single selection for now: at most
    // one member, so selected() is that key or 0; the set leaves room for multi-selection).
    // Only the user changes it (a click, the arrow keys, Home/End, PageUp/PageDown), and only
    // that calls on_select / select_hook. A key that stops being valid drops out of the set,
    // with nothing in its place; a collapse leaves it selected (hidden).
    mcrf::TreeKey selected() const { return selection_.empty() ? 0 : *selection_.begin(); }
    bool isSelected(mcrf::TreeKey key) const { return selection_.count(key) != 0; }
    // Select (0: none) and keep it in view. No on_select (only user changes report).
    void select(mcrf::TreeKey key);
    bool isExpanded(mcrf::TreeKey key) const { return expanded_.count(key) != 0; }
    // Expand (calling on_expand / expand_hook first; a raise or a false hook cancels) or collapse
    // (on_collapse / collapse_hook after). `all`: the subtree too. False when cancelled.
    bool expand(mcrf::TreeKey key, bool all = false);
    void collapse(mcrf::TreeKey key, bool all = false);
    // Expand the ancestors of `key` and scroll it into view.
    void reveal(mcrf::TreeKey key);
    void scrollTo(mcrf::TreeKey key);
    int topRow() const { return top_; }
    void setTopRow(int row);
    int visibleRowCount();                     // every flattened row (rebuilt if needed)
    int pageRows() const;                      // rows on screen
    mcrf::Vector2i cellSize() const { return surface_.cellSize(); }
    const mcrf::widgets::Surface& surface() const { return surface_; }   // the cells (tests read them)
    mcrf::TreeKey keyAt(mcrf::Vector2f local);   // the row under a local point (0: none)
    // Refresh the flattened rows now if the model or the expansion changed (render and input do).
    void sync();

    // Results. Python's callbacks take precedence over these.
    std::function<void(mcrf::TreeKey)> select_hook;
    std::function<bool(mcrf::TreeKey)> activate_hook;   // truthy: handled
    std::function<bool(mcrf::TreeKey)> expand_hook;     // false: cancel
    std::function<void(mcrf::TreeKey)> collapse_hook;
    // Row `key`'s check box was toggled to `checked`. The view changes nothing in a generic
    // model: the owner applies it here (the explorer: its TreeInspector's setChecked).
    std::function<void(mcrf::TreeKey, bool)> check_hook;
    std::unique_ptr<PyCallable> on_select, on_activate, on_expand, on_collapse, on_check;

    // ---- Python API ----------------------------------------------------------------------
    static int init(PyUITreeViewObject* self, PyObject* args, PyObject* kwds);
    static PyObject* repr(PyUITreeViewObject* self);
    static PyGetSetDef getsetters[];
    static PyMethodDef methods[];

private:
    struct VisRow {
        mcrf::TreeKey key;
        int depth;
        bool expandable;                       // has (or may lazily have) children
        uint64_t last_bits;                    // bit d: the ancestor at depth d (or the row) is a last child
    };
    struct RowCols { int expander, check, label; };   // cell columns (before the horizontal scroll)

    void rebuild();
    void flatten(mcrf::TreeKey key, int depth, uint64_t last_bits);
    void markPaint();
    void paint();
    RowCols columnsOf(const VisRow& r, const mcrf::TreeRow& row) const;
    int rowIndex(mcrf::TreeKey key) const;     // -1 if not visible
    int navigationRow() const;                 // where the keys move from (-1: nothing selected)
    void keepInView(int row);
    mcrf::Vector2f contentOrigin() const;

    void userSelect(mcrf::TreeKey key);        // select + on_select if it changed
    bool activate(mcrf::TreeKey key);          // true: handled
    void toggleCheck(mcrf::TreeKey key);
    bool hasActivateHandler() const;
    bool callExpand(mcrf::TreeKey key);        // on_expand / expand_hook; false: cancel
    void callCollapse(mcrf::TreeKey key);
    void callSelect(mcrf::TreeKey key);
    void callCheck(mcrf::TreeKey key, bool checked);
    PyObject* pyNode(mcrf::TreeKey key);       // new reference (None if not a node); Python views only
    mcrf::InputResult keyInput(const mcrf::InputEvent& ev);
    void reportFailure(const std::exception& e);

    std::shared_ptr<mcrf::TreeModel> model_;
    mcrf::NodeTreeModel* node_model_ = nullptr;   // model_ as a NodeTreeModel, if it is one
    std::unordered_set<mcrf::TreeKey> expanded_;
    std::unordered_set<mcrf::TreeKey> selection_;   // see selected()
    mcrf::TreeKey hovered_ = 0;
    mcrf::TreeKey anchor_ = 0;                   // the item at top_ (kept there across rebuilds)
    mcrf::TreeKey right_pressed_ = 0;            // the row a right press went to
    std::vector<VisRow> rows_;
    std::unordered_map<mcrf::TreeKey, int> index_;
    uint64_t built_gen_ = 0;
    bool rows_dirty_ = true;
    bool paint_dirty_ = true;
    int top_ = 0;
    int hscroll_ = 0;
    int indent_ = 2;
    bool guides_ = true;
    bool focused_ = false;
    double wheel_rem_ = 0.0;

    mcrf::Vector2f size_{240.f, 320.f};
    std::weak_ptr<UITreeView> self_;
    mcrf::widgets::Surface surface_;
    std::shared_ptr<PyTexture> atlas_;
    std::shared_ptr<PyFont> styled_font_;
    unsigned styled_size_ = 0;
    uint64_t styled_gen_ = 0;
    mcrf::render::RectShape box_;
};

namespace mcrfpydef {
    inline PyTypeObject PyUITreeViewType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.TreeView",
        .tp_basicsize = sizeof(PyUITreeViewObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)[](PyObject* self) {
            PyUITreeViewObject* obj = (PyUITreeViewObject*)self;
            PyObject_GC_UnTrack(self);
            if (obj->weakreflist != NULL) PyObject_ClearWeakRefs(self);
            if (obj->data && obj->data.use_count() <= 1) {   // #251
                obj->data->click_unregister();
                obj->data->on_enter_unregister();
                obj->data->on_exit_unregister();
                obj->data->on_move_unregister();
                obj->data->on_scroll_unregister();
                obj->data->focus_hooks_unregister();
            }
            obj->data.reset();
            Py_TYPE(self)->tp_free(self);
        },
        .tp_repr = (reprfunc)UITreeView::repr,
        .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE | Py_TPFLAGS_HAVE_GC,
        .tp_doc = PyDoc_STR(
            "TreeView(pos=None, size=None, root=None, show_root=False, indent=2, guides=True, on_select=None, "
            "on_activate=None, on_expand=None, on_collapse=None, on_check=None, theme=None, font=None, "
            "font_size=None, **kwargs)\n\n"
            "A tree of TreeNode rows (EXPERIMENTAL, #730; guide: docs/widgets.md), one selected at a time. A left click selects a\n"
            "row (on its expander: expands or collapses it; on its check box: toggles it). A right click\n"
            "or Enter activates the selected row (on_activate). Up/Down, Home/End, PageUp/PageDown move the\n"
            "selection; Right expands (or enters the first child), Left collapses (or goes to the parent),\n"
            "keypad * expands everything below, Space toggles the check box. The wheel scrolls. Nothing\n"
            "depends on how fast you click. Colours come from the theme, read live.\n\n"
            "Args:\n"
            "    pos (Vector): Top-left corner. Default (0, 0).\n"
            "    size (Vector): Size in pixels. Default (240, 320).\n"
            "    root (TreeNode | None): The tree (the node moves here from its old parent).\n"
            "    show_root (bool): Show the root as a row; False shows its children at the top level.\n"
            "    indent (int): Cells per level. Default 2.\n"
            "    guides (bool): Draw guide lines.\n"
            "    on_select (callable): on_select(node) when the user changes the selection (a click, the\n"
            "        arrow keys, Home/End, PageUp/PageDown); never for `selected = x`, a collapse or a\n"
            "        removal (a removed selected node leaves nothing selected).\n"
            "    on_activate (callable): on_activate(node) on a right click or Enter; a falsy return lets\n"
            "        Enter toggle the expansion and lets a right click pass to the ancestors.\n"
            "    on_expand (callable): on_expand(node) before a node expands (fill a lazy node's children\n"
            "        here); a raise cancels the expansion.\n"
            "    on_collapse (callable): on_collapse(node) after a node collapses.\n"
            "    on_check (callable): on_check(node, checked) after the user toggles a check box.\n"
            "    theme (Theme | None): Own theme; None uses mcrfpy.theme.\n"
            "    font (Font | None), font_size (int | None): Overrides of the theme's.\n\n"
            "Keyword Args:\n"
            "    on_click, visible, opacity, z_index, name, align, margin, horiz_margin, vert_margin,\n"
            "    parent: as for every drawable.\n"
        ),
        .tp_traverse = [](PyObject* self, visitproc visit, void* arg) -> int {
            return UIDrawable::traverseWrapper(self, ((PyUITreeViewObject*)self)->data, visit, arg);
        },
        .tp_clear = [](PyObject* self) -> int {
            return UIDrawable::clearWrapper(self, ((PyUITreeViewObject*)self)->data);
        },
        .tp_weaklistoffset = offsetof(PyUITreeViewObject, weakreflist),
        .tp_methods = UITreeView::methods,
        .tp_getset = UITreeView::getsetters,
        .tp_base = &mcrfpydef::PyDrawableType,
        .tp_init = (initproc)UITreeView::init,
        .tp_new = [](PyTypeObject* type, PyObject* args, PyObject* kwds) -> PyObject* {
            PyUITreeViewObject* self = (PyUITreeViewObject*)type->tp_alloc(type, 0);
            if (self) {
                self->weakreflist = nullptr;
                try {
                    self->data = std::make_shared<UITreeView>();
                    self->data->build(self->data);
                } catch (const std::exception& e) {
                    PyErr_Format(PyExc_RuntimeError, "TreeView: %s", e.what());
                    Py_DECREF(self);
                    return nullptr;
                }
            }
            return (PyObject*)self;
        }
    };
}
