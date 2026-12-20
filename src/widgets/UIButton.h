#pragma once
// #730 (plan-730 §1.2, §6.2, §7): mcrfpy.Button, an icon button, and mcrf::Tooltip, the caption
// a Button shows after theme.tooltip_delay of hover.
//
// A Button consumes left press/release (the press captures, #590), tracks hover for its colour,
// and takes no keyboard focus: a press on it leaves the focus where it is (keepsFocusOnPress), so
// clicking a toolbar button keeps typing in the text field. on_press() runs on a left release
// over the button that took the press; with toggle=True the release flips `toggled` first and
// calls on_toggle(toggled). Python's on_click runs first: truthy for the press means no
// activation. Colours come from the theme, read live.
//
// The tooltip is a native drawable in the popup layer of the root the button is under (the
// scene's Scene::popups, or the engine overlay's content), never wrapped and never hit-tested.
// The button times it on the WidgetClock (presentation timing; no input is interpreted by time).
#include "UIDrawable.h"
#include "UIBase.h"
#include "render/Geometry.h"   // #755 S3
#include "render/text/TextLayout.h"   // #755 S7
#include "PyDrawable.h"
#include "WidgetClock.h"
#include "widgets/WidgetCommon.h"
#include <functional>
#include <memory>
#include <optional>
#include <string>

class Scene;
namespace mcrf { struct Theme; }

namespace mcrf {

// A one-line caption on a box (tooltip_bg / tooltip_text). Native only: never wrapped, no
// handlers (transparent to every hit class).
class Tooltip : public UIDrawable {
public:
    std::string text;                          // UTF-8
    std::shared_ptr<Theme> own_theme;          // null: the global theme
    widgets::FontChoice font_choice;
    void render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx) override;
    PyObjectsEnum derived_type() override { return PyObjectsEnum::UINATIVE; }
    mcrf::FloatRect localBounds() const override { return {0.f, 0.f, size_.x, size_.y}; }
    mcrf::FloatRect layoutBounds() const override { return {position.x, position.y, size_.x, size_.y}; }
    void move(float dx, float dy) override { position += {dx, dy}; }
    void resize(float w, float h) override { size_ = {w, h}; }
    unsigned inputInterest() const override { return 0; }
    // Size the box for `text` with the current theme (box = text + 2 * padding).
    mcrf::Vector2f measure();

private:
    mcrf::Vector2f size_;
    mcrf::render::text::TextLayout label_;   // #755 S7
    mcrf::render::RectShape box_;
};

}  // namespace mcrf

class UIButton;
typedef struct {
    PyObject_HEAD
    std::shared_ptr<UIButton> data;
    PyObject* weakreflist;
} PyUIButtonObject;

class UIButton : public UIDrawable, public mcrf::ClockClient
{
public:
    UIButton();
    ~UIButton() override;

    // ---- UIDrawable --------------------------------------------------------------------
    void render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx) override;
    PyObjectsEnum derived_type() override { return PyObjectsEnum::UIBUTTON; }
    mcrf::FloatRect localBounds() const override { return {0.f, 0.f, size_.x, size_.y}; }
    mcrf::FloatRect layoutBounds() const override { return {position.x, position.y, size_.x, size_.y}; }
    void move(float dx, float dy) override { position += {dx, dy}; }
    void resize(float w, float h) override;
    unsigned sharedProperties() const override {
        return SHARED_POSITION | SHARED_SIZE | SHARED_OPACITY | SHARED_Z_INDEX;
    }
    unsigned inputInterest() const override;
    mcrf::InputResult onInput(const mcrf::InputEvent& ev) override;
    bool keepsFocusOnPress() const override { return true; }
    int traverseOwned(visitproc visit, void* arg) override;
    void clearOwned() override;

    // ---- ClockClient: the tooltip delay ----
    void tick(int now_ms) override;

    // ---- state ---------------------------------------------------------------------------
    std::string icon;                          // UTF-8, drawn centred
    std::optional<std::string> toggled_icon;   // none: `icon` when toggled too
    std::optional<std::string> tooltip;        // none: no tooltip
    bool toggle = false;
    bool toggled = false;                      // set from code: no on_toggle
    std::shared_ptr<mcrf::Theme> own_theme;
    mcrf::widgets::FontChoice font_choice;
    const mcrf::Theme& theme() const;
    // Fit the size to the icon (size=None): the icon's box plus theme.padding all round.
    bool auto_size = true;
    void fitSize();
    bool hovered() const { return hovered_; }
    bool pressed() const { return pressed_; }
    bool tooltipShown() const { return tip_shown_; }
    void hideTooltip();
    // Results. Python's on_press / on_toggle take precedence over the native hooks.
    std::function<void()> press_hook;
    std::function<void(bool)> toggle_hook;
    std::unique_ptr<PyCallable> on_press;
    std::unique_ptr<PyCallable> on_toggle;

    // ---- Python API ----------------------------------------------------------------------
    static int init(PyUIButtonObject* self, PyObject* args, PyObject* kwds);
    static PyObject* repr(PyUIButtonObject* self);
    static PyGetSetDef getsetters[];
    static PyMethodDef methods[];

private:
    void activate();
    void showTooltip();
    bool attachedAndVisible() const;
    const std::string& shownIcon() const { return toggled && toggled_icon ? *toggled_icon : icon; }

    mcrf::Vector2f size_{0.f, 0.f};
    mcrf::render::text::TextLayout label_;   // #755 S7
    mcrf::render::RectShape box_;
    bool hovered_ = false, pressed_ = false, pressed_over_ = false;
    mcrf::Vector2f pointer_;                     // the last hover position, in the root's space
    int hover_since_ = 0;
    std::shared_ptr<mcrf::Tooltip> tip_;
    bool tip_shown_ = false;
    std::weak_ptr<Scene> tip_scene_;           // where the tooltip is shown (else the overlay)
    bool tip_in_overlay_ = false;
};

namespace mcrfpydef {
    inline PyTypeObject PyUIButtonType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.Button",
        .tp_basicsize = sizeof(PyUIButtonObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)[](PyObject* self) {
            PyUIButtonObject* obj = (PyUIButtonObject*)self;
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
        .tp_repr = (reprfunc)UIButton::repr,
        .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE | Py_TPFLAGS_HAVE_GC,
        .tp_doc = PyDoc_STR(
            "Button(pos=None, size=None, icon='', tooltip=None, toggle=False, toggled=False, "
            "toggled_icon=None, on_press=None, on_toggle=None, theme=None, font=None, font_size=None, "
            "**kwargs)\n\n"
            "An icon button (EXPERIMENTAL, #730; guide: docs/widgets.md). A left press and release over it calls on_press();\n"
            "a toggle button flips `toggled` first and calls on_toggle(toggled). Hovering shows the\n"
            "tooltip after theme.tooltip_delay seconds. A press on a Button leaves the keyboard focus\n"
            "where it is. Colours come from the theme (button_bg, _hover, _pressed, _toggled,\n"
            "button_icon, button_icon_toggled), read live. on_click runs first: a truthy return for the\n"
            "press means no activation.\n\n"
            "The engine's icons are glyphs of its font: close \\u2715, minimize \\u2212, restore \\u2750,\n"
            "copy \\u2398, paste \\u2397, run \\u25b6, submit \\u23ce, clear \\u232b (see docs/widgets.md).\n\n"
            "Args:\n"
            "    pos (Vector): Top-left corner. Default (0, 0).\n"
            "    size (Vector | None): Size in pixels. None fits the icon plus theme.padding.\n"
            "    icon (str): Text drawn centred, usually one glyph.\n"
            "    tooltip (str | None): Caption shown on hover.\n"
            "    toggle (bool): A press flips `toggled`.\n"
            "    toggled (bool): The toggle state (setting it does not call on_toggle).\n"
            "    toggled_icon (str | None): The icon while toggled; None keeps `icon`.\n"
            "    on_press (callable): on_press() after a press and release over the button.\n"
            "    on_toggle (callable): on_toggle(toggled) after a user toggle.\n"
            "    theme (Theme | None): Own theme; None uses mcrfpy.theme.\n"
            "    font (Font | None), font_size (int | None): Override the theme's.\n\n"
            "Keyword Args:\n"
            "    on_click, visible, opacity, z_index, name, align, margin, horiz_margin, vert_margin,\n"
            "    parent: as for every drawable.\n"
        ),
        .tp_traverse = [](PyObject* self, visitproc visit, void* arg) -> int {
            return UIDrawable::traverseWrapper(self, ((PyUIButtonObject*)self)->data, visit, arg);
        },
        .tp_clear = [](PyObject* self) -> int {
            return UIDrawable::clearWrapper(self, ((PyUIButtonObject*)self)->data);
        },
        .tp_weaklistoffset = offsetof(PyUIButtonObject, weakreflist),
        .tp_methods = UIButton::methods,
        .tp_getset = UIButton::getsetters,
        .tp_base = &mcrfpydef::PyDrawableType,
        .tp_init = (initproc)UIButton::init,
        .tp_new = [](PyTypeObject* type, PyObject* args, PyObject* kwds) -> PyObject* {
            PyUIButtonObject* self = (PyUIButtonObject*)type->tp_alloc(type, 0);
            if (self) {
                self->data = std::make_shared<UIButton>();
                self->weakreflist = nullptr;
            }
            return (PyObject*)self;
        }
    };
}
