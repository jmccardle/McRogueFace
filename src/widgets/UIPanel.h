#pragma once
// #730 (plan-730 §1.4, §6.4, §6.5): mcrfpy.Panel, a titled window.
//
// Parts (private, in no children collection, never hit-tested as a group): `content`, an
// ordinary Frame below the title bar (Python sees it as panel.content), and the title-bar
// buttons: the caller's `buttons`, then minimize/restore and close (UIButton + Icons). The
// title bar's background, title text and the outline are drawn natively; the bar's empty area
// is the panel's own hit region.
//
// Input (decision D4: nothing depends on timing, there is no double-click):
//   - a LEFT press anywhere in the panel raises it among its siblings (raise_on_press), even one
//     a child consumes (pressWithin: the child still gets it); on the title bar it also starts a drag (captured, #590). The router's
//     press rule focuses the panel (it handles clicks and keys), and its FocusIn moves the focus
//     on to `focus_target` when that is set and focusable: a click on the title bar sends keys
//     to the text field inside. Keys the target passes bubble to the panel.
//   - a RIGHT press on the title bar is consumed (captured); its release over the title bar
//     toggles `minimized`. Right presses on the body pass.
//   - minimized: the content and the caller's buttons are hidden (visible=False, restored on
//     restore), the drawn and hit height is the title bar's; `size`/`h` report what is drawn and
//     `expanded_size` the size to restore. A panel holding the focus inside takes it itself;
//     restoring hands it back to `focus_target`.
//   - close button: Python on_close() (truthy = handled), else the C++ close_hook, else (or when
//     neither handled it) the panel hides (visible = False).
//   - resizable: a corner grip (◢, a native part above the content, so it works over a child that
//     fills the body) resizes the panel by a captured left drag; the top-left corner stays, the
//     size stops at a minimum (the title bar and one row) and, under the engine overlay, at the
//     window's edge. Hidden while minimized. A subclass's resize() sees every step.
//   - re-fit (#749): a panel on the engine overlay, or one with keep_inside, is brought back
//     inside its container when that is resized (containerResized): moved first, then shrunk if
//     larger, never below minimumSize(); a minimum larger than the container keeps the top-left
//     at the container's top-left. The container is the box `align` uses (the parent's unrotated
//     local box; the game resolution in a scene; the window on the overlay). A keep_inside panel's
//     drags (title bar and grip) stop at the container's edges too.
//   - on_resize(size) / resize_hook: after every change of the expanded size (an assignment, the
//     grip, a re-fit), once per change; never for the constructor's size or a minimize.
// Under the engine overlay a drag is clamped so the title bar stays reachable. Colours come
// from the theme (title_bg[_focused], title_text[_focused], panel_bg, panel_outline[_focused]),
// read live; "focused" means the root's focus is the panel or a descendant.
//
// Nothing here creates a Python object: the engine overlay may own panels (create()).
#include "UIDrawable.h"
#include "UIBase.h"
#include "render/Geometry.h"   // #755 S3
#include "render/text/TextLayout.h"   // #755 S7
#include "PyDrawable.h"
#include "widgets/WidgetCommon.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

class UIFrame;
class UIButton;
namespace mcrf { struct Theme; }

class UIPanel;

namespace mcrf {
// The resize grip of a resizable Panel: a native part (never wrapped), the bottom-right square.
class PanelGrip : public UIDrawable {
public:
    explicit PanelGrip(std::weak_ptr<UIPanel> panel) : panel_(std::move(panel)) {}
    void render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx) override;
    PyObjectsEnum derived_type() override { return PyObjectsEnum::UINATIVE; }
    mcrf::FloatRect localBounds() const override { return {0.f, 0.f, side, side}; }
    mcrf::FloatRect layoutBounds() const override { return {position.x, position.y, side, side}; }
    void move(float dx, float dy) override { position += {dx, dy}; }
    void resize(float w, float) override { side = w; }
    unsigned inputInterest() const override;
    mcrf::InputResult onInput(const mcrf::InputEvent& ev) override;
    float side = 12.f;
    bool resizing() const { return resizing_; }

private:
    std::weak_ptr<UIPanel> panel_;
    bool resizing_ = false;
    mcrf::Vector2f grab_;                 // panel size minus the grabbed point (panel-local)
    mcrf::render::text::TextLayout glyph_;   // #755 S7
};
}  // namespace mcrf

typedef struct {
    PyObject_HEAD
    std::shared_ptr<UIPanel> data;
    PyObject* weakreflist;
} PyUIPanelObject;

class UIPanel : public UIDrawable
{
public:
    UIPanel();
    ~UIPanel() override;

    // C++ construction: a panel with its parts built.
    static std::shared_ptr<UIPanel> create(mcrf::Vector2f size, const std::string& title = "");
    // Build the parts (content frame, minimize and close buttons). `self` is this panel's own
    // shared_ptr (the parts' parent link). Once.
    void build(const std::shared_ptr<UIPanel>& self);

    // ---- UIDrawable --------------------------------------------------------------------
    void render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx) override;
    PyObjectsEnum derived_type() override { return PyObjectsEnum::UIPANEL; }
    mcrf::FloatRect localBounds() const override;
    mcrf::FloatRect layoutBounds() const override;
    void move(float dx, float dy) override { position += {dx, dy}; }
    void resize(float w, float h) override;    // the expanded size (what restoring shows); on_resize
    void containerResized() override;          // #749: re-fit when on the overlay or keep_inside
    unsigned sharedProperties() const override {
        return SHARED_POSITION | SHARED_SIZE | SHARED_OPACITY | SHARED_Z_INDEX;
    }
    unsigned inputInterest() const override;
    mcrf::InputResult onInput(const mcrf::InputEvent& ev) override;
    std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>> inputChildren() override { return parts_; }
    void pressWithin(const mcrf::InputEvent& ev) override;   // a left press anywhere inside raises
    void releaseChild(UIDrawable* child) override;
    int traverseOwned(visitproc visit, void* arg) override;
    void clearOwned() override;

    // ---- state ---------------------------------------------------------------------------
    std::string title;                          // UTF-8, one line
    std::shared_ptr<mcrf::Theme> own_theme;     // null: the global theme
    mcrf::widgets::FontChoice font_choice;      // the title's font / size overrides
    const mcrf::Theme& theme() const;
    bool raise_on_press = true;

    bool closable() const { return closable_; }
    void setClosable(bool on);
    bool minimizable() const { return minimizable_; }
    void setMinimizable(bool on);
    bool minimized() const { return minimized_; }
    bool resizable() const { return resizable_; }
    void setResizable(bool on);
    // A user resize (the grip): `size` clamped to the minimum and, under the engine overlay, to
    // the window, then resize() (virtual: a subclass lays itself out).
    void userResize(mcrf::Vector2f size);
    mcrf::Vector2f minimumSize();
    // #749: keep the panel inside its container (re-fit on every resize of it; at once when
    // turned on; a title-bar drag stops at its edges, as the grip does). Overlay panels always
    // re-fit on a resize, whatever this says, and keep their drag rule (the title bar reachable).
    bool keepInside() const { return keep_inside_; }
    void setKeepInside(bool on);
    // Bring the panel inside its container now (see the header comment). No container: nothing.
    void refit();
    bool onOverlay() const;                     // a direct child of an engine overlay's root
    // Minimize or restore. `notify`: on_minimize / minimize_hook run after (they report a state
    // change, whoever made it: the panel's own input, the property, C++). Only the constructor's
    // minimized= passes false.
    void setMinimized(bool on, bool notify = true);
    mcrf::Vector2f expandedSize() const { return expanded_; }
    float titleHeight();                        // from the theme's font and padding
    std::shared_ptr<UIFrame> content() const { return content_.lock(); }

    // The drawable a click on the panel sends keys to (a descendant). Not owned.
    std::shared_ptr<UIDrawable> focusTarget() const { return focus_target_.lock(); }
    void setFocusTarget(const std::shared_ptr<UIDrawable>& d) { focus_target_ = d; }

    // The caller's title-bar buttons (left of minimize/close), in order. Each moves in: it
    // leaves its old parent first (#442). Throws std::logic_error when one cannot be adopted
    // (Python callers check canAdopt for every button before calling, so nothing moves then).
    std::vector<std::shared_ptr<UIButton>> buttons() const;
    void setButtons(const std::vector<std::shared_ptr<UIButton>>& buttons);

    // A part's visibility as its owner sees it: while minimized, the content and the caller's
    // buttons are hidden and remember the visibility restoring gives back; these read and
    // write that (the explorer's check box goes through them). Any other drawable: `visible`.
    bool partVisible(const UIDrawable& part) const;
    void setPartVisible(UIDrawable& part, bool on);

    bool focusWithin() const;                   // the root's focus is the panel or below
    void raise();                               // above its siblings (z_index)
    void close();                               // what the close button does

    // Results. Python's on_close / on_minimize take precedence over the native hooks.
    std::function<bool()> close_hook;           // truthy: handled (the panel stays)
    std::function<void(bool)> minimize_hook;
    std::function<void(mcrf::Vector2f)> resize_hook;   // #749: the new expanded size
    std::unique_ptr<PyCallable> on_close;
    std::unique_ptr<PyCallable> on_minimize;
    std::unique_ptr<PyCallable> on_resize;      // #749; a Python subclass's method counts too

    // ---- Python API ----------------------------------------------------------------------
    static int init(PyUIPanelObject* self, PyObject* args, PyObject* kwds);
    static PyObject* repr(PyUIPanelObject* self);
    static PyGetSetDef getsetters[];
    static PyMethodDef methods[];

private:
    void layout();                              // parts' geometry from the size and the theme
    void rebuildParts();
    bool inTitleBar(mcrf::Vector2f local);
    void clampToOverlay(mcrf::WindowId window);
    void minimizeChanged();                     // on_minimize / minimize_hook
    void sizeChanged();                         // #749: on_resize / resize_hook
    bool containerSize(mcrf::Vector2f& out) const;   // #749: the box a re-fit keeps it in
    bool quiet_resize_ = false;                 // the constructor's size is not a change
    bool keep_inside_ = false;

    std::weak_ptr<UIPanel> self_;
    mcrf::Vector2f expanded_{400.f, 300.f};
    bool closable_ = true, minimizable_ = true, minimized_ = false, resizable_ = false;
    std::shared_ptr<mcrf::PanelGrip> grip_;   // built on first setResizable(true); in parts_ while resizable
    bool content_was_visible_ = true;
    std::vector<bool> buttons_were_visible_;
    // Ownership (#441): every part has ONE strong owner, so a part's wrapper can prove it owns
    // the part exclusively (mcrf::owns_exclusively) and report what the part holds (a content
    // child's callbacks, a button's on_press) to the cycle collector. Shown parts are owned by
    // parts_; minimize / close while not shown by parked_. The named members only point.
    std::weak_ptr<UIFrame> content_;
    std::weak_ptr<UIButton> min_btn_, close_btn_;
    std::vector<std::weak_ptr<UIButton>> buttons_;
    // [content, caller's buttons..., minimize, close]: draw and hit-test order.
    std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>> parts_;
    std::vector<std::shared_ptr<UIButton>> parked_;   // minimize / close while not shown
    std::weak_ptr<UIDrawable> focus_target_;
    uint64_t laid_gen_ = 0;
    float title_h_ = 0.f;
    bool right_pressed_ = false;                // a right press on the title bar is held
    mcrf::render::text::TextLayout title_text_;   // #755 S7
    mcrf::render::RectShape box_;
};

namespace mcrfpydef {
    inline PyTypeObject PyUIPanelType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.Panel",
        .tp_basicsize = sizeof(PyUIPanelObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)[](PyObject* self) {
            PyUIPanelObject* obj = (PyUIPanelObject*)self;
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
        .tp_repr = (reprfunc)UIPanel::repr,
        .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE | Py_TPFLAGS_HAVE_GC,
        .tp_doc = PyDoc_STR(
            "Panel(pos=None, size=None, title='', closable=True, minimizable=True, minimized=False, "
            "focus_target=None, buttons=(), on_close=None, on_minimize=None, raise_on_press=True, theme=None, "
            "font=None, font_size=None, *, resizable=False, keep_inside=False, on_resize=None, **kwargs)\n\n"
            "A titled window (EXPERIMENTAL, #730; guide: docs/widgets.md). Put drawables in panel.content (a Frame below the\n"
            "title bar, clipping its children). Any left press in the panel raises it above its siblings,\n"
            "even one a child takes (the child still gets it);\n"
            "on the title bar it also focuses the panel (sending keys on to focus_target, if set) and a\n"
            "drag moves it. A right click on the title bar minimizes or restores it. The close button\n"
            "calls on_close(); unless that returns True the panel hides (visible = False). Nothing\n"
            "depends on how fast you click. The title bar shows whether the panel or something in it\n"
            "has the focus. With resizable=True a corner grip resizes it by dragging; on_resize(size) reports\n"
            "every change of its size. With keep_inside=True it is brought back inside its parent (or the game\n"
            "resolution) when that shrinks. Colours come from the theme, read live.\n\n"
            "Args:\n"
            "    pos (Vector): Top-left corner. Default (0, 0).\n"
            "    size (Vector): Size in pixels, title bar included. Default (400, 300).\n"
            "    title (str): One line drawn in the title bar.\n"
            "    closable (bool), minimizable (bool): Show the close / minimize buttons.\n"
            "    minimized (bool): Start minimized.\n"
            "    focus_target (Drawable | None): A drawable in the panel that a click on the panel\n"
            "        sends keys to (a TextArea, a TreeView).\n"
            "    buttons (tuple of Button): More title-bar buttons, left of minimize and close.\n"
            "    on_close (callable): on_close() when the close button is pressed; True keeps the panel.\n"
            "    on_minimize (callable): on_minimize(minimized) after it is minimized or restored.\n"
            "    raise_on_press (bool): Any left press in it raises the panel (z_index). Default True.\n"
            "    resizable (bool): Show a corner grip that resizes the panel by dragging. Default False.\n"
            "    keep_inside (bool): Re-fit inside the parent's box (in a scene: the game resolution) when\n"
            "        it is resized. Default False; panels of the developer tools always re-fit.\n"
            "    on_resize (callable): on_resize(size: Vector) after each change of the panel's size.\n"
            "    theme (Theme | None): Own theme; None uses mcrfpy.theme.\n"
            "    font (Font | None), font_size (int | None): The title's, overriding the theme's.\n\n"
            "Keyword Args:\n"
            "    on_click, visible, opacity, z_index, name, align, margin, horiz_margin, vert_margin,\n"
            "    parent: as for every drawable.\n"
        ),
        .tp_traverse = [](PyObject* self, visitproc visit, void* arg) -> int {
            return UIDrawable::traverseWrapper(self, ((PyUIPanelObject*)self)->data, visit, arg);
        },
        .tp_clear = [](PyObject* self) -> int {
            return UIDrawable::clearWrapper(self, ((PyUIPanelObject*)self)->data);
        },
        .tp_weaklistoffset = offsetof(PyUIPanelObject, weakreflist),
        .tp_methods = UIPanel::methods,
        .tp_getset = UIPanel::getsetters,
        .tp_base = &mcrfpydef::PyDrawableType,
        .tp_init = (initproc)UIPanel::init,
        .tp_new = [](PyTypeObject* type, PyObject* args, PyObject* kwds) -> PyObject* {
            PyUIPanelObject* self = (PyUIPanelObject*)type->tp_alloc(type, 0);
            if (self) {
                self->weakreflist = nullptr;
                try {
                    self->data = std::make_shared<UIPanel>();
                    self->data->build(self->data);
                } catch (const std::exception& e) {
                    PyErr_Format(PyExc_RuntimeError, "Panel: %s", e.what());
                    Py_DECREF(self);
                    return nullptr;
                }
            }
            return (PyObject*)self;
        }
    };
}
