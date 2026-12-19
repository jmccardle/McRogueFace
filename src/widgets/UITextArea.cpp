#include "widgets/UITextArea.h"
#include "Clipboard.h"
#include "FontAtlas.h"
#include "GridData.h"
#include "InputDocs.h"
#include "McRFPy_API.h"
#include "McRFPy_Doc.h"
#include "PyDrawable.h"
#include "PyFont.h"
#include "PyGridData.h"
#include "PySceneObject.h"
#include "PyWrap.h"
#include "TerminalLayer.h"
#include "Theme.h"
#include "UICaption.h"
#include "UIFrame.h"
#include "UIGridView.h"
#include <algorithm>
#include <cmath>
#include <sstream>
#include <stdexcept>

using mcrf::InputKind;
using mcrf::InputResult;

UITextArea::UITextArea(Mode mode) : mode_(mode) {}

UITextArea::~UITextArea() = default;

std::shared_ptr<UITextArea> UITextArea::create(Mode mode, sf::Vector2f size, size_t scrollback)
{
    auto w = std::make_shared<UITextArea>(mode);
    w->size_ = size;
    w->scrollback_ = scrollback;
    w->build(w);
    return w;
}

void UITextArea::build(const std::shared_ptr<UITextArea>& self)
{
    if (term_) throw std::logic_error("TextArea: already built");
    if (self.get() != this) throw std::logic_error("TextArea::build: `self` is another widget");
    self_ = self;
    view_ = std::make_shared<UIGridView>();
    view_->fill_color = sf::Color::Transparent;   // the widget's own background shows through
    // A fresh view cannot be an ancestor of the widget; checked as every parent link is (#442).
    if (!UIDrawable::canAdopt(self, view_.get())) {
        PyErr_Clear();
        throw std::logic_error("TextArea: its view cannot be its own ancestor");
    }
    view_->setParent(self);   // render invalidation walks up through the widget (#427/#446)
    restyle();                // the atlas, the grid and the terminal
}

PyObjectsEnum UITextArea::derived_type()
{
    return PyObjectsEnum::UITEXTAREA;
}

const mcrf::Theme& UITextArea::theme() const
{
    return mcrf::themeOf(own_theme);
}

int UITextArea::columns() const { return grid_ ? grid_->grid_w : 0; }
int UITextArea::rows() const { return grid_ ? grid_->grid_h : 0; }

sf::Vector2i UITextArea::cellSize() const
{
    return atlas_ ? sf::Vector2i(atlas_->sprite_width, atlas_->sprite_height) : sf::Vector2i(1, 1);
}

sf::Vector2f UITextArea::contentOrigin() const
{
    const float pad = theme().padding;
    return {pad, pad};
}

sf::Vector2f UITextArea::cellAt(sf::Vector2f local) const
{
    const sf::Vector2f o = contentOrigin();
    const sf::Vector2i c = cellSize();
    return {(local.x - o.x) / static_cast<float>(c.x), (local.y - o.y) / static_cast<float>(c.y)};
}

// ---- styling ------------------------------------------------------------------------------

void UITextArea::restyle()
{
    const mcrf::Theme& t = theme();
    auto font = mcrf::widgets::effectiveFont(font_choice, t);
    const unsigned size = mcrf::widgets::effectiveFontSize(font_choice, t);
    if (!font) throw std::runtime_error("no font: mcrfpy.default_font could not be loaded");
    const bool font_moved = font != styled_font_ || size != styled_size_ || !atlas_;
    if (!font_moved && t.generation == styled_gen_ && term_) return;
    if (font_moved) {
        atlas_ = mcrf::sharedFontAtlas(font, size, mcrf::AtlasCharset::Widget);
        styled_font_ = font;
        styled_size_ = size;
    }
    rebuildGrid();
    applyTheme(t);
    styled_gen_ = t.generation;
}

void UITextArea::fontChanged()
{
    styled_size_ = 0;   // forces the next restyle() to look the atlas up again
    if (term_) restyle();
}

void UITextArea::rebuildGrid()
{
    const sf::Vector2i cell = cellSize();
    const float pad = theme().padding;
    const int cols = std::max(1, static_cast<int>(std::floor((size_.x - 2.f * pad) / cell.x)));
    const int rws = mode_ == Mode::Input
        ? 1 : std::max(1, static_cast<int>(std::floor((size_.y - 2.f * pad) / cell.y)));
    if (!term_) {
        term_ = std::make_shared<TerminalLayer>(0, cols, rws, atlas_, mode_ == Mode::Log ? scrollback_ : 0);
        term_->scroll_on_input = false;
        term_->show_cursor = mode_ != Mode::Log;   // a scrollback shows no cursor
    } else {
        if (grid_ && grid_->grid_w == cols && grid_->grid_h == rws && term_->texture == atlas_) return;
        if (grid_) grid_->removeLayer(term_);   // an attached layer is never resized
        if (term_->texture != atlas_) {
            term_->texture = atlas_;
            term_->textureChanged();
        }
        if (term_->grid_x != cols || term_->grid_y != rws) term_->resizeTerminal(cols, rws);
        term_->pending_output.clear();   // a size report has no program to go to
    }
    grid_ = std::make_shared<GridData>(cols, rws, atlas_);
    grid_->native_owner = true;   // audit A6: the default-texture path must never run here
    grid_->attachLayer(term_);
    UIGridView::bind(view_, grid_);
    view_->sizeToMap();
    view_->setDefaultCamera();
    view_->ensureRenderTextureSize();
    markDirty();
}

void UITextArea::applyTheme(const mcrf::Theme& t)
{
    term_->setForeground(t.text);
    term_->setBackground(nullptr);   // default-background cells are not drawn: input_bg shows
    term_->setSelectionBackground(&t.selection_bg);
    term_->setPalette({});           // the built-in palette, then the theme's colours over it
    std::vector<sf::Color> pal = term_->palette();
    for (size_t i = 0; i < 16; ++i) pal[i] = t.ansi[i];
    term_->setPalette(pal);
    term_->setIgnoreColors(!color_);
    markDirty();
}

void UITextArea::setColor(bool on)
{
    color_ = on;
    if (term_) term_->setIgnoreColors(!on);
    markDirty();
}

void UITextArea::setErrorSink(std::function<void(const std::string&)> sink)
{
    if (term_) term_->error_sink = std::move(sink);
}

void UITextArea::reportFailure(const std::exception& e)
{
    if (term_) {
        term_->reportError(e);
        return;
    }
    PyErr_Format(PyExc_RuntimeError, "TextArea: %s", e.what());
    mcrf::print_callback_exception();
}

void UITextArea::resize(float w, float h)
{
    size_ = {std::max(0.f, w), std::max(0.f, h)};
    if (!term_) return;
    try {
        rebuildGrid();
    } catch (const std::exception& e) {
        reportFailure(e);   // a size setter cannot raise; the terminal's error report says why
    }
    markDirty();
}

// ---- drawing ------------------------------------------------------------------------------

void UITextArea::render(sf::Vector2f offset, sf::RenderTarget& target)
{
    if (!visible || !term_) return;
    try {
        restyle();
    } catch (const std::exception& e) {
        reportFailure(e);
        return;
    }
    const mcrf::Theme& t = theme();
    box_.setPosition(position);
    box_.setSize(size_);
    box_.setFillColor(mcrf::widgets::faded(focused_ ? t.input_bg_focused : t.input_bg, opacity));
    box_.setOutlineColor(mcrf::widgets::faded(focused_ ? t.input_outline_focused : t.input_outline, opacity));
    box_.setOutlineThickness(-t.outline_thickness);   // inside the box: bounds stay the size
    target.draw(box_, sf::Transform().translate(offset));
    view_->position = contentOrigin();
    view_->box.setPosition(view_->position);
    view_->opacity = opacity;
    view_->render(offset + position, target);
}

// ---- log mode -----------------------------------------------------------------------------

void UITextArea::write(const std::string& bytes)
{
    if (mode_ != Mode::Log) throw std::logic_error("write() needs a log TextArea (log=True)");
    std::string out;
    out.reserve(bytes.size() + bytes.size() / 32 + 1);
    for (char c : bytes) {
        if (c == '\n' && !last_was_cr_) out.push_back('\r');
        out.push_back(c);
        last_was_cr_ = c == '\r';
    }
    const long long off = term_->scrollOffset();
    const size_t before = follow_tail ? 0 : term_->scrollbackRows();
    term_->feed(out);
    if (!follow_tail && off == 0) {
        const size_t after = term_->scrollbackRows();
        if (after > before) term_->setScrollOffset(static_cast<long long>(after - before));
    }
    term_->pending_output.clear();   // replies to queries have no program to go to
    markDirty();
}

long long UITextArea::scrollOffset() const { return term_ ? term_->scrollOffset() : 0; }

void UITextArea::setScrollOffset(long long rows_back)
{
    if (mode_ != Mode::Log) throw std::logic_error("not a log TextArea");
    term_->setScrollOffset(rows_back);
    markDirty();
}

std::string UITextArea::logText() { return term_->allText(); }

bool UITextArea::selectedText(std::string& out)
{
    out.clear();
    if (mode_ == Mode::Log) return term_->selectedText(out);
    return false;
}

bool UITextArea::selectAll()
{
    bool any = false;
    if (mode_ == Mode::Log) any = term_->selectAll();
    markDirty();
    return any;
}

void UITextArea::clearLog()
{
    if (mode_ != Mode::Log) throw std::logic_error("not a log TextArea");
    term_->clearSelection();
    term_->feed(std::string("\x1b[0m\x1b[H\x1b[2J\x1b[3J"));
    last_was_cr_ = false;
    markDirty();
}

bool UITextArea::copy()
{
    std::string text;
    if (!selectedText(text)) return false;
    std::string err;
    const auto st = mcrf::clipboard::set(text, &err);
    switch (st) {
        case mcrf::clipboard::Status::Ok: return true;
        case mcrf::clipboard::Status::NoEngine: throw std::runtime_error("clipboard: no engine");
        case mcrf::clipboard::Status::ContainsNul: throw std::runtime_error("clipboard: the selection contains NUL");
        case mcrf::clipboard::Status::BackendError: throw std::runtime_error("clipboard: " + err);
    }
    return false;
}

InputResult UITextArea::logInput(const mcrf::InputEvent& ev)
{
    switch (ev.kind) {
        case InputKind::MouseButton: {
            if (ev.button != sf::Mouse::Left) return InputResult::Pass;   // right clicks are the ancestors'
            const sf::Vector2f c = cellAt(ev.local);
            const auto action = ev.state == mcrf::KeyState::Pressed ? TerminalLayer::MouseAction::Press
                                                                    : TerminalLayer::MouseAction::Release;
            term_->mouseInput(c.x, c.y, sf::Mouse::Left, action, ev.mods);
            markDirty();
            return InputResult::Consumed;   // the press captures: the drag selects
        }
        case InputKind::MouseMove: {
            if (!(ev.buttons_down & (1u << sf::Mouse::Left))) return InputResult::Pass;
            const sf::Vector2f c = cellAt(ev.local);
            term_->mouseInput(c.x, c.y, std::nullopt, TerminalLayer::MouseAction::Motion, ev.mods);
            markDirty();
            return InputResult::Pass;
        }
        case InputKind::Scroll: {
            // Three rows per notch (+y up = back into the history); fractions carry over.
            wheel_rem_ += ev.scroll.y * 3.0;
            const long long rows = static_cast<long long>(wheel_rem_);
            wheel_rem_ -= static_cast<double>(rows);
            if (rows == 0) return InputResult::Pass;
            const long long before = term_->scrollOffset();
            term_->scrollBy(rows);
            if (term_->scrollOffset() == before) return InputResult::Pass;   // at an end: the wheel passes
            markDirty();
            return InputResult::Consumed;
        }
        case InputKind::Key: {
            if (ev.state == mcrf::KeyState::Released) return InputResult::Pass;
            const bool prim = mcrf::widgets::primary(ev.mods);
            if (prim && ev.key == sf::Keyboard::C) {
                return copy() ? InputResult::Consumed : InputResult::Pass;
            }
            if (prim && ev.key == sf::Keyboard::A) {
                selectAll();
                return InputResult::Consumed;
            }
            if (ev.key == sf::Keyboard::PageUp || ev.key == sf::Keyboard::PageDown) {
                const long long page = std::max(1, rows() - 1);
                const long long before = term_->scrollOffset();
                term_->scrollBy(ev.key == sf::Keyboard::PageUp ? page : -page);
                if (term_->scrollOffset() == before) return InputResult::Pass;
                markDirty();
                return InputResult::Consumed;
            }
            return InputResult::Pass;
        }
        default:
            return InputResult::Pass;
    }
}

// ---- input --------------------------------------------------------------------------------

unsigned UITextArea::inputInterest() const
{
    using mcrf::inputBit;
    unsigned bits = drawableInterest(pythonHandlers());
    bits |= inputBit(InputKind::MouseButton) | inputBit(InputKind::Scroll) | inputBit(InputKind::Key) |
            inputBit(InputKind::FocusIn) | inputBit(InputKind::FocusOut);
    if (mode_ != Mode::Log) bits |= inputBit(InputKind::Text);
    return bits;
}

InputResult UITextArea::onInput(const mcrf::InputEvent& ev)
{
    if (ev.kind == InputKind::FocusIn || ev.kind == InputKind::FocusOut) {
        focused_ = ev.kind == InputKind::FocusIn;
        markDirty();
        return pythonInput(ev);
    }
    // A draggable widget is moved by a left drag (UIDrawable's gesture) and does not select.
    if ((draggable_ || dragging_) && (ev.kind == InputKind::MouseButton || ev.kind == InputKind::MouseMove))
        return UIDrawable::onInput(ev);
    // The Python hooks run first: a truthy return means the widget does nothing with the event.
    const InputResult py = pythonInput(ev);
    if (py != InputResult::Pass || McRFPy_API::exitPending() || !term_) return py;
    try {
        switch (mode_) {
            case Mode::Log: return logInput(ev);
            default: return InputResult::Pass;
        }
    } catch (const std::exception& e) {
        reportFailure(e);
        return InputResult::Failed;
    }
}

int UITextArea::traverseOwned(visitproc visit, void* arg)
{
    return UIDrawable::traverseOwned(visit, arg);
}

void UITextArea::clearOwned()
{
    UIDrawable::clearOwned();
}

// =============================================================================================
// Python API
// =============================================================================================

namespace {

UITextArea* widget_of(PyObject* self)
{
    auto* o = reinterpret_cast<PyUITextAreaObject*>(self);
    if (!o->data || !o->data->built()) {
        PyErr_SetString(PyExc_RuntimeError, "TextArea is not initialized");
        return nullptr;
    }
    return o->data.get();
}

// Raise the C++ exception as Python's: ValueError for invalid_argument, AttributeError for a
// member of the other mode (logic_error), RuntimeError for the rest.
void raise_from(const std::exception& e)
{
    if (dynamic_cast<const std::invalid_argument*>(&e)) PyErr_SetString(PyExc_ValueError, e.what());
    else if (dynamic_cast<const std::logic_error*>(&e)) PyErr_SetString(PyExc_AttributeError, e.what());
    else PyErr_SetString(PyExc_RuntimeError, e.what());
}

bool need_mode(UITextArea* w, UITextArea::Mode m, const char* member)
{
    if (w->mode() == m) return true;
    const char* want = m == UITextArea::Mode::Log ? "a log TextArea (log=True)"
                     : m == UITextArea::Mode::Document ? "a document TextArea (log=False)" : "a TextInput";
    PyErr_Format(PyExc_AttributeError, "%s needs %s", member, want);
    return false;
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

// ---- properties ----

PyObject* get_log(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w) return nullptr;
    return PyBool_FromLong(w->mode() == UITextArea::Mode::Log);
}

PyObject* get_text(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w) return nullptr;
    try {
        return str_of(w->logText());
    } catch (const std::exception& e) { raise_from(e); return nullptr; }
}

int set_text(PyObject* self, PyObject* value, void*)
{
    auto* w = widget_of(self);
    if (!w || refuse_delete(value, "text")) return -1;
    PyErr_SetString(PyExc_AttributeError, "a log TextArea's text is read-only: use write() and clear()");
    return -1;
}

PyObject* get_selected_text(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w) return nullptr;
    try {
        std::string s;
        w->selectedText(s);
        return str_of(s);
    } catch (const std::exception& e) { raise_from(e); return nullptr; }
}

PyObject* get_scroll(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w) return nullptr;
    try {
        return PyLong_FromLongLong(w->scrollOffset());
    } catch (const std::exception& e) { raise_from(e); return nullptr; }
}

int set_scroll(PyObject* self, PyObject* value, void*)
{
    auto* w = widget_of(self);
    if (!w || refuse_delete(value, "scroll")) return -1;
    int rows = 0;
    if (!PyLong_Check(value) || PyBool_Check(value)) {
        PyErr_Format(PyExc_TypeError, "scroll must be an int, not %.200s", Py_TYPE(value)->tp_name);
        return -1;
    }
    if (!mcrf::to_int(value, rows, "scroll")) return -1;
    try {
        w->setScrollOffset(rows);
    } catch (const std::exception& e) { raise_from(e); return -1; }
    return 0;
}

PyObject* get_scrollback(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w || !need_mode(w, UITextArea::Mode::Log, "scrollback")) return nullptr;
    return PyLong_FromSize_t(w->scrollback());
}

PyObject* get_follow_tail(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w || !need_mode(w, UITextArea::Mode::Log, "follow_tail")) return nullptr;
    return PyBool_FromLong(w->follow_tail);
}

int set_follow_tail(PyObject* self, PyObject* value, void*)
{
    auto* w = widget_of(self);
    if (!w || refuse_delete(value, "follow_tail") || !need_mode(w, UITextArea::Mode::Log, "follow_tail")) return -1;
    return to_bool(value, w->follow_tail, "follow_tail") ? 0 : -1;
}

PyObject* get_color(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w) return nullptr;
    return PyBool_FromLong(w->color());
}

int set_color(PyObject* self, PyObject* value, void*)
{
    auto* w = widget_of(self);
    if (!w || refuse_delete(value, "color")) return -1;
    bool on = true;
    if (!to_bool(value, on, "color")) return -1;
    w->setColor(on);
    return 0;
}

PyObject* get_theme(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w) return nullptr;
    return mcrf::widgets::themeToPython(w->own_theme);
}

int set_theme(PyObject* self, PyObject* value, void*)
{
    auto* w = widget_of(self);
    if (!w || refuse_delete(value, "theme")) return -1;
    std::shared_ptr<mcrf::Theme> t;
    if (!mcrf::widgets::themeFromPython(value, t)) return -1;
    const auto old = w->own_theme;
    w->own_theme = t;
    try {
        w->restyle();
    } catch (const std::exception& e) {
        w->own_theme = old;
        raise_from(e);
        return -1;
    }
    return 0;
}

PyObject* get_font(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w) return nullptr;
    return mcrf::widgets::fontToPython(w->font_choice);
}

int set_font(PyObject* self, PyObject* value, void*)
{
    auto* w = widget_of(self);
    if (!w || refuse_delete(value, "font")) return -1;
    const auto old = w->font_choice;
    if (!mcrf::widgets::fontFromPython(value, w->font_choice)) return -1;
    try {
        w->fontChanged();
    } catch (const std::exception& e) {
        w->font_choice = old;
        raise_from(e);
        return -1;
    }
    return 0;
}

PyObject* get_font_size(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w) return nullptr;
    return mcrf::widgets::fontSizeToPython(w->font_choice);
}

int set_font_size(PyObject* self, PyObject* value, void*)
{
    auto* w = widget_of(self);
    if (!w || refuse_delete(value, "font_size")) return -1;
    const auto old = w->font_choice;
    if (!mcrf::widgets::fontSizeFromPython(value, w->font_choice)) return -1;
    try {
        w->fontChanged();
    } catch (const std::exception& e) {
        w->font_choice = old;
        raise_from(e);
        return -1;
    }
    return 0;
}

PyObject* get_cell_size(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w) return nullptr;
    const sf::Vector2i c = w->cellSize();
    return PyVector(sf::Vector2f(static_cast<float>(c.x), static_cast<float>(c.y))).pyObject();
}

// ---- methods ----

PyObject* m_write(PyObject* self, PyObject* arg)
{
    auto* w = widget_of(self);
    if (!w || !need_mode(w, UITextArea::Mode::Log, "write()")) return nullptr;
    std::string bytes;
    if (!mcrf::widgets::textOrBytes(arg, bytes, "write() argument")) return nullptr;
    try {
        w->write(bytes);
    } catch (const std::exception& e) { raise_from(e); return nullptr; }
    Py_RETURN_NONE;
}

PyObject* m_copy(PyObject* self, PyObject*)
{
    auto* w = widget_of(self);
    if (!w) return nullptr;
    try {
        return PyBool_FromLong(w->copy());
    } catch (const std::exception& e) { raise_from(e); return nullptr; }
}

PyObject* m_select_all(PyObject* self, PyObject*)
{
    auto* w = widget_of(self);
    if (!w) return nullptr;
    try {
        w->selectAll();
    } catch (const std::exception& e) { raise_from(e); return nullptr; }
    Py_RETURN_NONE;
}

PyObject* m_clear(PyObject* self, PyObject*)
{
    auto* w = widget_of(self);
    if (!w) return nullptr;
    try {
        w->clearLog();
    } catch (const std::exception& e) { raise_from(e); return nullptr; }
    Py_RETURN_NONE;
}

}  // namespace

typedef PyUITextAreaObject PyObjectType;

PyGetSetDef UITextArea::getsetters[] = {
    MCRF_WIDGET_GETSETTERS(UITEXTAREA, "TextArea"),
    {"log", get_log, nullptr,
     MCRF_PROPERTY(log, "Whether this is a scrollback (bool, read-only). Fixed at construction."), nullptr},
    {"text", get_text, set_text,
     MCRF_PROPERTY(text, "The text (str). Log mode: the screen and the history as plain text, read-only "
                         "(write() appends, clear() empties)."), nullptr},
    {"selected_text", get_selected_text, nullptr,
     MCRF_PROPERTY(selected_text, "The selected text (str, read-only); '' when nothing is selected."), nullptr},
    {"scroll", get_scroll, set_scroll,
     MCRF_PROPERTY(scroll, "Log mode: rows scrolled back into the history (int); 0 shows the newest output. "
                           "Clamped to the history."), nullptr},
    {"scrollback", get_scrollback, nullptr,
     MCRF_PROPERTY(scrollback, "Log mode: lines of history kept (int, read-only; approximate)."), nullptr},
    {"follow_tail", get_follow_tail, set_follow_tail,
     MCRF_PROPERTY(follow_tail, "Log mode: while the view is at the bottom, new output scrolls it along (bool). "
                                "Output while scrolled back never moves the view; scrolling back to the bottom "
                                "follows again. False keeps the view where it is."), nullptr},
    {"color", get_color, set_color,
     MCRF_PROPERTY(color, "Draw colours (bool). False draws every cell in the default colours; the colours "
                          "are kept, so True restores them."), nullptr},
    {"theme", get_theme, set_theme,
     MCRF_PROPERTY(theme, "This widget's own theme (Theme | None). None uses the global mcrfpy.theme."), nullptr},
    {"font", get_font, set_font,
     MCRF_PROPERTY(font, "Font override (Font | None). None uses the theme's font."), nullptr},
    {"font_size", get_font_size, set_font_size,
     MCRF_PROPERTY(font_size, "Text size override in pixels (int | None). None uses the theme's."), nullptr},
    {"cell_size", get_cell_size, nullptr,
     MCRF_PROPERTY(cell_size, "Size of one character cell in pixels (Vector, read-only). The cells start "
                              "theme.padding pixels inside the top-left corner."), nullptr},
    {NULL}
};

PyMethodDef UITextArea::methods[] = {
    UIDRAWABLE_METHODS,
    {"write", (PyCFunction)m_write, METH_O,
     MCRF_METHOD(TextArea, write,
         MCRF_SIG("(text: str | bytes)", "None"),
         MCRF_DESC("Log mode: append output. ANSI escape sequences are interpreted (colours, bold, cursor "
                   "motion, clears); a lone \\n starts a new line; a lone \\r returns to the line's start."),
         MCRF_ARGS_START
         MCRF_ARG("text", "Text (UTF-8 encoded) or bytes")
         MCRF_RAISES("AttributeError", "On a document TextArea")
     )},
    {"copy", (PyCFunction)m_copy, METH_NOARGS,
     MCRF_METHOD(TextArea, copy,
         MCRF_SIG("()", "bool"),
         MCRF_DESC("Copy the selection to the clipboard (mcrfpy.clipboard)."),
         MCRF_RETURNS("True if something was copied, False when nothing is selected")
         MCRF_RAISES("RuntimeError", "If the clipboard refuses")
     )},
    {"select_all", (PyCFunction)m_select_all, METH_NOARGS,
     MCRF_METHOD(TextArea, select_all,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Select all the text (log mode: the screen and the history).")
     )},
    {"clear", (PyCFunction)m_clear, METH_NOARGS,
     MCRF_METHOD(TextArea, clear,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Remove all the text (log mode: the screen and the history).")
     )},
    {NULL}
};

PyObject* UITextArea::repr(PyUITextAreaObject* self)
{
    std::ostringstream ss;
    auto& d = self->data;
    if (!d) {
        ss << "<TextArea (invalid internal object)>";
    } else {
        ss << "<TextArea" << (d->mode() == Mode::Log ? " log" : "") << " pos=(" << d->position.x << ", "
           << d->position.y << ") size=(" << d->size_.x << ", " << d->size_.y << ")";
        if (d->built()) ss << " cells=" << d->columns() << "x" << d->rows();
        ss << ">";
    }
    const std::string s = ss.str();
    return PyUnicode_DecodeUTF8(s.data(), static_cast<Py_ssize_t>(s.size()), "replace");
}

int UITextArea::init(PyUITextAreaObject* self, PyObject* args, PyObject* kwds)
{
    if (self->data && self->data->built()) {
        PyErr_SetString(PyExc_RuntimeError, "a TextArea cannot be initialized twice");
        return -1;
    }
    PyObject *pos_obj = nullptr, *size_obj = nullptr, *log_obj = nullptr, *text_obj = nullptr;
    PyObject *follow_obj = nullptr, *color_obj = nullptr, *theme_obj = nullptr, *font_obj = nullptr,
             *font_size_obj = nullptr;
    long long scrollback = 10000;
    PyObject* click_handler = nullptr;
    int visible = 1;
    double opacity = 1.0;
    int z_index = 0;
    const char* name = nullptr;
    PyObject* align_obj = nullptr;
    double margin = 0.0, horiz_margin = -1.0, vert_margin = -1.0;
    PyObject* parent_obj = nullptr;

    static const char* kwlist[] = {
        "pos", "size", "log", "text", "scrollback", "follow_tail", "color", "theme", "font", "font_size",
        "on_click", "visible", "opacity", "z_index", "name", "align", "margin", "horiz_margin", "vert_margin",
        "parent", nullptr};
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OOOOLOOOOOOpdizOdddO", const_cast<char**>(kwlist),
                                     &pos_obj, &size_obj, &log_obj, &text_obj, &scrollback, &follow_obj,
                                     &color_obj, &theme_obj, &font_obj, &font_size_obj, &click_handler, &visible,
                                     &opacity, &z_index, &name, &align_obj, &margin, &horiz_margin, &vert_margin,
                                     &parent_obj))
        return -1;
    if (!mcrf::require_finite(opacity, "opacity") || !mcrf::require_finite(margin, "margin") ||
        !mcrf::require_finite(horiz_margin, "horiz_margin") || !mcrf::require_finite(vert_margin, "vert_margin"))
        return -1;

    auto& d = self->data;
    bool log = false;
    if (log_obj && !to_bool(log_obj, log, "log")) return -1;
    if (!log) {
        PyErr_SetString(PyExc_NotImplementedError, "TextArea: only log=True (a scrollback) is available yet");
        return -1;
    }
    d->mode_ = Mode::Log;
    if (scrollback < 0) {
        PyErr_SetString(PyExc_ValueError, "scrollback must be >= 0");
        return -1;
    }
    d->scrollback_ = static_cast<size_t>(scrollback);
    if (pos_obj && pos_obj != Py_None) {
        sf::Vector2f p;
        if (!mcrf::to_vector2f(pos_obj, p, "pos")) return -1;
        d->position = p;
    }
    if (size_obj && size_obj != Py_None) {
        sf::Vector2f s;
        if (!mcrf::to_vector2f(size_obj, s, "size")) return -1;
        if (s.x < 0 || s.y < 0) {
            PyErr_SetString(PyExc_ValueError, "size must not be negative");
            return -1;
        }
        d->size_ = s;
    }
    if (follow_obj && !to_bool(follow_obj, d->follow_tail, "follow_tail")) return -1;
    if (color_obj && !to_bool(color_obj, d->color_, "color")) return -1;
    if (!mcrf::widgets::themeFromPython(theme_obj, d->own_theme)) return -1;
    if (!mcrf::widgets::fontFromPython(font_obj, d->font_choice)) return -1;
    if (!mcrf::widgets::fontSizeFromPython(font_size_obj, d->font_choice)) return -1;
    std::string text;
    if (text_obj && !mcrf::widgets::pyString(text_obj, text, "text")) return -1;
    if (click_handler && click_handler != Py_None) {
        if (!PyCallable_Check(click_handler)) {
            PyErr_SetString(PyExc_TypeError, "on_click must be callable");
            return -1;
        }
        d->click_register(click_handler);
    }
    d->visible = visible != 0;
    d->assignOpacity(static_cast<float>(opacity));
    d->initZIndex(z_index, args, kwds, kwlist);
    if (name) d->name = name;
    UIDRAWABLE_PROCESS_ALIGNMENT(d, align_obj, margin, horiz_margin, vert_margin);

    try {
        d->build(d);
        if (!text.empty()) d->write(text);
    } catch (const std::exception& e) {
        raise_from(e);
        return -1;
    }

    if (mcrf::register_wrapper(d->serial_number, (PyObject*)self) < 0) return -1;
    d->is_python_subclass = (PyObject*)Py_TYPE(self) != (PyObject*)&mcrfpydef::PyUITextAreaType;
    UIDRAWABLE_ATTACH_TO_PARENT(parent_obj, self);
    return 0;
}
