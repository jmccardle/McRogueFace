#include "widgets/UIButton.h"
#include "GameEngine.h"
#include "McRFPy_API.h"
#include "McRFPy_Doc.h"
#include "PyFont.h"
#include "PyGridData.h"
#include "PySceneObject.h"
#include "UIGridView.h"
#include "EngineOverlay.h"
#include "PyWrap.h"
#include "Resources.h"
#include "Scene.h"
#include "Theme.h"
#include "UIFrame.h"
#include "Utf8.h"
#include <algorithm>
#include <cmath>
#include <sstream>

using mcrf::InputKind;
using mcrf::InputResult;
using mcrf::PyRef;

// ---- Tooltip -----------------------------------------------------------------------------------

namespace {

// Lay an sf::Text out for `utf8` in the theme's (or the override's) font. False with no font.
bool styleText(sf::Text& t, const std::string& utf8, const mcrf::widgets::FontChoice& fc, const mcrf::Theme& theme,
               mcrf::Color colour)
{
    auto font = mcrf::widgets::effectiveFont(fc, theme);
    if (!font) return false;
    t.setFont(font->font);
    t.setCharacterSize(mcrf::widgets::effectiveFontSize(fc, theme));
    t.setString(mcrf::from_utf8(utf8));   // #477
    t.setFillColor(colour);
    return true;
}

// The box the text needs: its ink width (getLocalBounds, on every backend), and the font's line
// height (so one-glyph labels of different shapes get the same height and baseline).
mcrf::Vector2f textExtent(const sf::Text& t)
{
    const sf::Font* f = t.getFont();
    const float line = f ? f->getLineSpacing(t.getCharacterSize()) : static_cast<float>(t.getCharacterSize());
    return {std::max(t.getLocalBounds().width, 0.f), line};
}

// Draw `t` centred in a box at `topleft` of `size`: horizontally by its ink, vertically by the
// line (the same baseline for every label of a size).
void drawCentred(sf::Text& t, mcrf::Vector2f topleft, mcrf::Vector2f size, sf::RenderTarget& target)
{
    const mcrf::FloatRect ink = t.getLocalBounds();
    const mcrf::Vector2f ext = textExtent(t);
    t.setPosition(std::round(topleft.x + (size.x - ink.width) / 2.f - ink.left),
                  std::round(topleft.y + (size.y - ext.y) / 2.f));
    target.draw(t);
}

}  // namespace

namespace mcrf {

mcrf::Vector2f Tooltip::measure()
{
    const Theme& t = themeOf(own_theme);
    if (!styleText(label_, text, font_choice, t, t.tooltip_text)) return size_;
    const mcrf::Vector2f ext = textExtent(label_);
    size_ = {std::ceil(ext.x + 2.f * t.padding), std::ceil(ext.y + 2.f * t.padding)};
    return size_;
}

void Tooltip::render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx)
{
    sf::RenderTarget& target = ctx.legacyTarget();   // #755: migration hatch
    if (!visible) return;
    const Theme& t = themeOf(own_theme);
    if (!styleText(label_, text, font_choice, t, widgets::faded(t.tooltip_text, opacity))) return;
    box_.setPosition(offset + position);
    box_.setSize(size_);
    box_.setFillColor(widgets::faded(t.tooltip_bg, opacity));
    target.draw(box_);
    drawCentred(label_, offset + position, size_, target);
}

}  // namespace mcrf

// ---- Button ------------------------------------------------------------------------------------

UIButton::UIButton() = default;

UIButton::~UIButton()
{
    hideTooltip();   // the popup layer holds the tooltip: take it out
}

const mcrf::Theme& UIButton::theme() const
{
    return mcrf::themeOf(own_theme);
}

void UIButton::fitSize()
{
    if (!auto_size) return;
    const mcrf::Theme& t = theme();
    if (!styleText(label_, shownIcon(), font_choice, t, t.button_icon)) return;
    const mcrf::Vector2f ext = textExtent(label_);
    // Square at least: a one-glyph icon is as wide as it is tall.
    const float h = std::ceil(ext.y + 2.f * t.padding);
    const float w = std::max(h, std::ceil(ext.x + 2.f * t.padding));
    if (size_.x != w || size_.y != h) {
        size_ = {w, h};
        markDirty();
    }
}

void UIButton::resize(float w, float h)
{
    size_ = {std::max(0.f, w), std::max(0.f, h)};
    auto_size = false;
    markDirty();
}

void UIButton::render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx)
{
    sf::RenderTarget& target = ctx.legacyTarget();   // #755: migration hatch
    if (!visible) return;
    fitSize();   // the theme's font or padding may have changed
    const mcrf::Theme& t = theme();
    mcrf::Color bg = t.button_bg;
    if (pressed_ && pressed_over_) bg = t.button_bg_pressed;
    else if (toggle && toggled) bg = t.button_bg_toggled;
    else if (hovered_) bg = t.button_bg_hover;
    const mcrf::Color fg = toggle && toggled ? t.button_icon_toggled : t.button_icon;
    box_.setPosition(offset + position);
    box_.setSize(size_);
    box_.setFillColor(mcrf::widgets::faded(bg, opacity));
    target.draw(box_);
    if (!shownIcon().empty() && styleText(label_, shownIcon(), font_choice, t, mcrf::widgets::faded(fg, opacity)))
        drawCentred(label_, offset + position, size_, target);
}

// ---- input -----------------------------------------------------------------------------------

unsigned UIButton::inputInterest() const
{
    using mcrf::inputBit;
    return drawableInterest(pythonHandlers()) | inputBit(InputKind::MouseButton) | mcrf::kHoverKinds |
           inputBit(InputKind::Scroll);
}

InputResult UIButton::onInput(const mcrf::InputEvent& ev)
{
    // #730: a Button acts on every left press, so on a draggable one the drag takes the left
    // button (as on a draggable TextArea): the mouse moves it, it is not pressed by clicking.
    if (inDrag(ev) || (draggable_ && ev.kind == InputKind::MouseButton && ev.button == mcrf::MouseButton::Left)) {
        if (ev.kind == InputKind::MouseButton) hideTooltip();
        return UIDrawable::onInput(ev);
    }
    switch (ev.kind) {
        case InputKind::MouseEnter:
            hovered_ = true;
            pointer_ = ev.pos;
            if (tooltip && !tip_shown_) {
                hover_since_ = mcrf::WidgetClock::now();
                if (theme().tooltip_delay <= 0.f) showTooltip();
                else startTicking();
            }
            markDirty();
            return pythonInput(ev);
        case InputKind::MouseExit:
            hovered_ = false;
            hideTooltip();
            markDirty();
            return pythonInput(ev);
        case InputKind::MouseMove:
            if (ev.over) pointer_ = ev.pos;
            if (pressed_ && ev.over != pressed_over_) {
                pressed_over_ = ev.over;   // the pressed colour only while over the button
                markDirty();
            }
            return pythonInput(ev);
        case InputKind::Scroll:
            hideTooltip();   // the wheel hides it; the wheel is not the button's
            return pythonInput(ev);
        case InputKind::MouseButton: {
            const InputResult py = pythonInput(ev);
            if (ev.button != mcrf::MouseButton::Left) return py;
            if (ev.state == mcrf::KeyState::Pressed) {
                hideTooltip();
                if (py != InputResult::Pass || McRFPy_API::exitPending()) return py;   // on_click took it
                pressed_ = true;
                pressed_over_ = true;
                markDirty();
                return InputResult::Consumed;   // the press captures (#590)
            }
            // A release: activate if this button took the press and the pointer is still over it.
            const bool was = pressed_;
            pressed_ = false;
            markDirty();
            if (!was) return py;
            if (ev.over && py == InputResult::Pass && !McRFPy_API::exitPending()) activate();
            return InputResult::Consumed;
        }
        default:
            return pythonInput(ev);
    }
}

void UIButton::activate()
{
    if (toggle) {
        toggled = !toggled;
        fitSize();
        markDirty();
        if (on_toggle && !on_toggle->isNone()) {
            PyRef cb(Py_NewRef(on_toggle->borrow()));   // the callback may replace itself
            PyRef r(PyObject_CallOneArg(cb.get(), toggled ? Py_True : Py_False));
            if (!r) mcrf::print_callback_error("Button on_toggle");
        } else if (toggle_hook) {
            toggle_hook(toggled);
        }
        if (McRFPy_API::exitPending()) return;
    }
    if (on_press && !on_press->isNone()) {
        mcrf::widgets::callIgnoringResult(on_press->borrow(), {}, "Button on_press");
    } else if (press_hook) {
        press_hook();
    }
}

int UIButton::traverseOwned(visitproc visit, void* arg)
{
    MCRF_VISIT(UIDrawable::traverseOwned(visit, arg));
    MCRF_VISIT(mcrf::visit_callable(on_press, visit, arg));
    MCRF_VISIT(mcrf::visit_callable(on_toggle, visit, arg));
    return 0;
}

void UIButton::clearOwned()
{
    UIDrawable::clearOwned();
    on_press.reset();
    on_toggle.reset();
}

// ---- the tooltip -----------------------------------------------------------------------------

bool UIButton::attachedAndVisible() const
{
    if (!visible) return false;
    const UIDrawable* top = this;
    for (auto p = getParent(); p; p = p->getParent()) {
        if (!p->visible) return false;
        top = p.get();
    }
    if (Resources::game && Resources::game->overlay().contains(*this)) return true;
    return !top->parent_scene.expired();
}

void UIButton::tick(int now_ms)
{
    if (!hovered_ || !tooltip || !attachedAndVisible()) {
        hideTooltip();
        stopTicking();
        return;
    }
    if (!tip_shown_ && now_ms - hover_since_ >= static_cast<int>(std::lround(theme().tooltip_delay * 1000.f)))
        showTooltip();
    // While shown it keeps ticking, so a button hidden or removed under a still pointer takes its
    // tooltip with it.
}

void UIButton::showTooltip()
{
    if (!tooltip || tip_shown_ || !Resources::game) return;
    if (!attachedAndVisible()) return;
    if (!tip_) tip_ = std::make_shared<mcrf::Tooltip>();
    tip_->text = *tooltip;
    tip_->own_theme = own_theme;
    tip_->font_choice = font_choice;
    const mcrf::Vector2f sz = tip_->measure();
    // Where it goes: the engine overlay (window pixels) or the scene's popup layer (game
    // coordinates). Below the pointer, flipped and shifted to stay inside the root.
    mcrf::Vector2f root_size;
    tip_in_overlay_ = Resources::game->overlay().contains(*this);
    std::shared_ptr<Scene> scene;
    if (tip_in_overlay_) {
        const mcrf::FloatRect r = Resources::game->overlay().root()->localBounds();
        root_size = {r.width, r.height};
    } else {
        const UIDrawable* top = this;
        for (auto p = getParent(); p; p = p->getParent()) top = p.get();
        scene = top->parent_scene.lock();
        if (!scene) return;
        const mcrf::Vector2u res = Resources::game->getGameResolution();
        root_size = {static_cast<float>(res.x), static_cast<float>(res.y)};
    }
    const float below = 20.f;   // clear of a typical pointer
    mcrf::Vector2f p{pointer_.x, pointer_.y + below};
    if (p.y + sz.y > root_size.y) p.y = pointer_.y - sz.y - 4.f;
    if (p.x + sz.x > root_size.x) p.x = root_size.x - sz.x;
    p.x = std::max(0.f, p.x);
    p.y = std::max(0.f, p.y);
    // The scene's popups draw at the scene's offset, as its elements do.
    tip_->position = scene ? p - scene->position : p;
    if (tip_in_overlay_) {
        Resources::game->overlay().add(tip_);
    } else {
        scene->addPopup(tip_);
        tip_scene_ = scene;
    }
    tip_shown_ = true;
    startTicking();
    markDirty();
}

void UIButton::hideTooltip()
{
    if (!tip_shown_) return;
    tip_shown_ = false;
    if (tip_in_overlay_) {
        // Not through the engine (which may be gone when a button dies at exit): the tooltip is
        // a child of the overlay's root and takes no input, so leaving it is all removal is.
        tip_->removeFromParent();
    } else if (auto s = tip_scene_.lock()) {
        s->removePopup(tip_.get());
    }
    tip_scene_.reset();
    tip_in_overlay_ = false;
    markDirty();
}

// =============================================================================================
// Python API
// =============================================================================================

namespace {

UIButton* button_of(PyObject* self)
{
    auto* o = reinterpret_cast<PyUIButtonObject*>(self);
    if (!o->data) {
        PyErr_SetString(PyExc_RuntimeError, "Button is not initialized");
        return nullptr;
    }
    return o->data.get();
}

bool refuse_delete(PyObject* value, const char* name)
{
    if (value) return false;
    PyErr_Format(PyExc_AttributeError, "cannot delete %s", name);
    return true;
}

bool to_bool(PyObject* value, bool& out, const char* name)
{
    if (!PyBool_Check(value)) {
        PyErr_Format(PyExc_TypeError, "%s must be a bool, not %.200s", name, Py_TYPE(value)->tp_name);
        return false;
    }
    out = value == Py_True;
    return true;
}

PyObject* str_of(const std::string& s)
{
    return PyUnicode_DecodeUTF8(s.data(), static_cast<Py_ssize_t>(s.size()), "replace");
}

// A label: one line of text with no control characters.
bool to_label(PyObject* value, std::string& out, const char* name)
{
    return mcrf::widgets::pyLabel(value, out, name);   // a rejected label leaves the old one
}

bool to_optional_label(PyObject* value, std::optional<std::string>& out, const char* name)
{
    if (value == Py_None) {
        out.reset();
        return true;
    }
    std::string s;
    if (!to_label(value, s, name)) return false;
    out = std::move(s);
    return true;
}

PyObject* from_optional(const std::optional<std::string>& s)
{
    if (!s) Py_RETURN_NONE;
    return str_of(*s);
}

bool set_callable(std::unique_ptr<PyCallable>& c, PyObject* value, const char* name)
{
    if (value == Py_None) {
        c.reset();
        return true;
    }
    if (!PyCallable_Check(value)) {
        PyErr_Format(PyExc_TypeError, "%s must be callable or None", name);
        return false;
    }
    c = std::make_unique<PyCallable>(value);
    return true;
}

PyObject* get_callable(const std::unique_ptr<PyCallable>& c)
{
    if (c && !c->isNone()) return Py_NewRef(c->borrow());
    Py_RETURN_NONE;
}

PyObject* get_icon(PyObject* self, void*)
{
    auto* b = button_of(self);
    return b ? str_of(b->icon) : nullptr;
}

int set_icon(PyObject* self, PyObject* value, void*)
{
    auto* b = button_of(self);
    if (!b || refuse_delete(value, "icon") || !to_label(value, b->icon, "icon")) return -1;
    b->fitSize();
    b->markDirty();
    return 0;
}

PyObject* get_toggled_icon(PyObject* self, void*)
{
    auto* b = button_of(self);
    return b ? from_optional(b->toggled_icon) : nullptr;
}

int set_toggled_icon(PyObject* self, PyObject* value, void*)
{
    auto* b = button_of(self);
    if (!b || refuse_delete(value, "toggled_icon") || !to_optional_label(value, b->toggled_icon, "toggled_icon"))
        return -1;
    b->fitSize();
    b->markDirty();
    return 0;
}

PyObject* get_tooltip(PyObject* self, void*)
{
    auto* b = button_of(self);
    return b ? from_optional(b->tooltip) : nullptr;
}

int set_tooltip(PyObject* self, PyObject* value, void*)
{
    auto* b = button_of(self);
    if (!b || refuse_delete(value, "tooltip")) return -1;
    std::optional<std::string> t;
    if (!to_optional_label(value, t, "tooltip")) return -1;
    b->hideTooltip();
    b->tooltip = std::move(t);
    return 0;
}

PyObject* get_toggle(PyObject* self, void*)
{
    auto* b = button_of(self);
    return b ? PyBool_FromLong(b->toggle) : nullptr;
}

int set_toggle(PyObject* self, PyObject* value, void*)
{
    auto* b = button_of(self);
    if (!b || refuse_delete(value, "toggle") || !to_bool(value, b->toggle, "toggle")) return -1;
    b->markDirty();
    return 0;
}

PyObject* get_toggled(PyObject* self, void*)
{
    auto* b = button_of(self);
    return b ? PyBool_FromLong(b->toggled) : nullptr;
}

int set_toggled(PyObject* self, PyObject* value, void*)
{
    auto* b = button_of(self);
    if (!b || refuse_delete(value, "toggled") || !to_bool(value, b->toggled, "toggled")) return -1;
    b->fitSize();
    b->markDirty();
    return 0;
}

PyObject* get_on_press(PyObject* self, void*)
{
    auto* b = button_of(self);
    return b ? get_callable(b->on_press) : nullptr;
}

int set_on_press(PyObject* self, PyObject* value, void*)
{
    auto* b = button_of(self);
    if (!b || refuse_delete(value, "on_press")) return -1;
    return set_callable(b->on_press, value, "on_press") ? 0 : -1;
}

PyObject* get_on_toggle(PyObject* self, void*)
{
    auto* b = button_of(self);
    return b ? get_callable(b->on_toggle) : nullptr;
}

int set_on_toggle(PyObject* self, PyObject* value, void*)
{
    auto* b = button_of(self);
    if (!b || refuse_delete(value, "on_toggle")) return -1;
    return set_callable(b->on_toggle, value, "on_toggle") ? 0 : -1;
}

PyObject* get_theme(PyObject* self, void*)
{
    auto* b = button_of(self);
    return b ? mcrf::widgets::themeToPython(b->own_theme) : nullptr;
}

int set_theme(PyObject* self, PyObject* value, void*)
{
    auto* b = button_of(self);
    if (!b || refuse_delete(value, "theme") || !mcrf::widgets::themeFromPython(value, b->own_theme)) return -1;
    b->fitSize();
    b->markDirty();
    return 0;
}

PyObject* get_font(PyObject* self, void*)
{
    auto* b = button_of(self);
    return b ? mcrf::widgets::fontToPython(b->font_choice) : nullptr;
}

int set_font(PyObject* self, PyObject* value, void*)
{
    auto* b = button_of(self);
    if (!b || refuse_delete(value, "font") || !mcrf::widgets::fontFromPython(value, b->font_choice)) return -1;
    b->fitSize();
    b->markDirty();
    return 0;
}

PyObject* get_font_size(PyObject* self, void*)
{
    auto* b = button_of(self);
    return b ? mcrf::widgets::fontSizeToPython(b->font_choice) : nullptr;
}

int set_font_size(PyObject* self, PyObject* value, void*)
{
    auto* b = button_of(self);
    if (!b || refuse_delete(value, "font_size") || !mcrf::widgets::fontSizeFromPython(value, b->font_choice))
        return -1;
    b->fitSize();
    b->markDirty();
    return 0;
}

PyObject* get_tooltip_shown(PyObject* self, void*)
{
    auto* b = button_of(self);
    return b ? PyBool_FromLong(b->tooltipShown()) : nullptr;
}

PyObject* get_pressed(PyObject* self, void*)
{
    auto* b = button_of(self);
    return b ? PyBool_FromLong(b->pressed()) : nullptr;
}

PyObject* get_hovered(PyObject* self, void*)
{
    auto* b = button_of(self);
    return b ? PyBool_FromLong(b->hovered()) : nullptr;
}

}  // namespace

typedef PyUIButtonObject PyObjectType;

PyGetSetDef UIButton::getsetters[] = {
    MCRF_WIDGET_GETSETTERS(UIBUTTON, "Button"),
    {"icon", get_icon, set_icon,
     MCRF_PROPERTY(icon, "The text drawn centred, usually one glyph of the engine font (str)."), nullptr},
    {"toggled_icon", get_toggled_icon, set_toggled_icon,
     MCRF_PROPERTY(toggled_icon, "The icon while toggled (str | None); None keeps `icon`."), nullptr},
    {"tooltip", get_tooltip, set_tooltip,
     MCRF_PROPERTY(tooltip, "Caption shown after theme.tooltip_delay seconds of hover (str | None)."), nullptr},
    {"toggle", get_toggle, set_toggle,
     MCRF_PROPERTY(toggle, "Whether a press flips `toggled` (bool)."), nullptr},
    {"toggled", get_toggled, set_toggled,
     MCRF_PROPERTY(toggled, "The toggle state (bool). Setting it does not call on_toggle."), nullptr},
    {"on_press", get_on_press, set_on_press,
     MCRF_PROPERTY(on_press, "Called as on_press() after a left press and release over the button "
                             "(Callable | None). Its return is not read."), nullptr},
    {"on_toggle", get_on_toggle, set_on_toggle,
     MCRF_PROPERTY(on_toggle, "Called as on_toggle(toggled) after a user toggle, before on_press "
                              "(Callable | None). Its return is not read."), nullptr},
    {"theme", get_theme, set_theme,
     MCRF_PROPERTY(theme, "This widget's own theme (Theme | None). None uses the global mcrfpy.theme."), nullptr},
    {"font", get_font, set_font,
     MCRF_PROPERTY(font, "Font override (Font | None). None uses the theme's font."), nullptr},
    {"font_size", get_font_size, set_font_size,
     MCRF_PROPERTY(font_size, "Icon size override in pixels (int | None). None uses the theme's."), nullptr},
    {"tooltip_shown", get_tooltip_shown, nullptr,
     MCRF_PROPERTY(tooltip_shown, "Whether the tooltip is showing (bool, read-only)."), nullptr},
    {"pressed", get_pressed, nullptr,
     MCRF_PROPERTY(pressed, "Whether the left button went down on it and is still held (bool, read-only)."),
     nullptr},
    {"hovered", get_hovered, nullptr,
     MCRF_PROPERTY(hovered, "Whether the pointer is over it (bool, read-only)."), nullptr},
    {NULL}
};

PyMethodDef UIButton::methods[] = {
    UIDRAWABLE_METHODS,
    {NULL}
};

PyObject* UIButton::repr(PyUIButtonObject* self)
{
    std::ostringstream ss;
    auto& d = self->data;
    if (!d) ss << "<Button (invalid internal object)>";
    else ss << "<Button icon='" << d->icon << "' pos=(" << d->position.x << ", " << d->position.y << ") size=("
            << d->size_.x << ", " << d->size_.y << ")" << (d->toggle ? (d->toggled ? " toggled" : " untoggled") : "")
            << ">";
    const std::string s = ss.str();
    return PyUnicode_DecodeUTF8(s.data(), static_cast<Py_ssize_t>(s.size()), "replace");
}

int UIButton::init(PyUIButtonObject* self, PyObject* args, PyObject* kwds)
{
    PyObject *pos_obj = nullptr, *size_obj = nullptr, *icon_obj = nullptr, *tooltip_obj = nullptr,
             *toggle_obj = nullptr, *toggled_obj = nullptr, *toggled_icon_obj = nullptr, *press_obj = nullptr,
             *toggle_cb_obj = nullptr, *theme_obj = nullptr, *font_obj = nullptr, *font_size_obj = nullptr;
    PyObject* click = nullptr;
    int visible = 1;
    double opacity = 1.0;
    int z_index = 0;
    const char* name = nullptr;
    PyObject* align = nullptr;
    double margin = 0.0, horiz_margin = -1.0, vert_margin = -1.0;
    PyObject* parent = nullptr;
    static const char* kwlist[] = {
        "pos", "size", "icon", "tooltip", "toggle", "toggled", "toggled_icon", "on_press", "on_toggle", "theme",
        "font", "font_size", "on_click", "visible", "opacity", "z_index", "name", "align", "margin",
        "horiz_margin", "vert_margin", "parent", nullptr};
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OOOOOOOOOOOOOpdizOdddO", const_cast<char**>(kwlist), &pos_obj,
                                     &size_obj, &icon_obj, &tooltip_obj, &toggle_obj, &toggled_obj,
                                     &toggled_icon_obj, &press_obj, &toggle_cb_obj, &theme_obj, &font_obj,
                                     &font_size_obj, &click, &visible, &opacity, &z_index, &name, &align, &margin,
                                     &horiz_margin, &vert_margin, &parent))
        return -1;
    if (!mcrf::require_finite(opacity, "opacity") || !mcrf::require_finite(margin, "margin") ||
        !mcrf::require_finite(horiz_margin, "horiz_margin") || !mcrf::require_finite(vert_margin, "vert_margin"))
        return -1;
    auto& d = self->data;
    if (pos_obj && pos_obj != Py_None) {
        mcrf::Vector2f p;
        if (!mcrf::to_vector2f(pos_obj, p, "pos")) return -1;
        d->position = p;
    }
    if (size_obj && size_obj != Py_None) {
        mcrf::Vector2f s;
        if (!mcrf::to_vector2f(size_obj, s, "size")) return -1;
        if (s.x < 0 || s.y < 0) {
            PyErr_SetString(PyExc_ValueError, "size must not be negative");
            return -1;
        }
        d->size_ = s;
        d->auto_size = false;
    }
    if (icon_obj && !to_label(icon_obj, d->icon, "icon")) return -1;
    if (tooltip_obj && !to_optional_label(tooltip_obj, d->tooltip, "tooltip")) return -1;
    if (toggle_obj && !to_bool(toggle_obj, d->toggle, "toggle")) return -1;
    if (toggled_obj && !to_bool(toggled_obj, d->toggled, "toggled")) return -1;
    if (toggled_icon_obj && !to_optional_label(toggled_icon_obj, d->toggled_icon, "toggled_icon")) return -1;
    if (press_obj && !set_callable(d->on_press, press_obj, "on_press")) return -1;
    if (toggle_cb_obj && !set_callable(d->on_toggle, toggle_cb_obj, "on_toggle")) return -1;
    if (!mcrf::widgets::themeFromPython(theme_obj, d->own_theme)) return -1;
    if (!mcrf::widgets::fontFromPython(font_obj, d->font_choice)) return -1;
    if (!mcrf::widgets::fontSizeFromPython(font_size_obj, d->font_choice)) return -1;
    if (click && click != Py_None) {
        if (!PyCallable_Check(click)) {
            PyErr_SetString(PyExc_TypeError, "on_click must be callable");
            return -1;
        }
        d->click_register(click);
    }
    d->visible = visible != 0;
    d->assignOpacity(static_cast<float>(opacity));
    d->initZIndex(z_index, args, kwds, kwlist);
    if (name) d->name = name;
    d->fitSize();
    UIDRAWABLE_PROCESS_ALIGNMENT(d, align, margin, horiz_margin, vert_margin);
    if (mcrf::register_wrapper(d->serial_number, (PyObject*)self) < 0) return -1;
    d->is_python_subclass = (PyObject*)Py_TYPE(self) != (PyObject*)&mcrfpydef::PyUIButtonType;
    UIDRAWABLE_ATTACH_TO_PARENT(parent, self);
    return 0;
}
