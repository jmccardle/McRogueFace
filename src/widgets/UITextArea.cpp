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
    return mode_ == Mode::Input ? PyObjectsEnum::UITEXTINPUT : PyObjectsEnum::UITEXTAREA;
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
    if (auto_height_) size_.y = static_cast<float>(cellSize().y) + 2.f * t.padding;   // one row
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
        invalidatePaint();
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
    if (mode_ == Mode::Log) {
        term_->setIgnoreColors(!color_);
    } else {
        const sf::Color syn[mcrf::text::kTagCount] = {
            t.syntax_keyword, t.syntax_keyword_constant, t.syntax_soft_keyword, t.syntax_builtin,
            t.syntax_definition, t.syntax_string, t.syntax_number, t.syntax_comment, t.syntax_op, t.syntax_prompt};
        for (int i = 0; i < mcrf::text::kTagCount; ++i) pal[static_cast<size_t>(kSyntaxSlot + i)] = syn[i];
        pal[kSelectionSlot] = t.selection_bg;
        pal[kMutedSlot] = t.text_muted;
        term_->setPalette(pal);
        applySurfaceModes(t);
    }
    markDirty();
}

void UITextArea::applySurfaceModes(const mcrf::Theme& t)
{
    term_->setCursorColour(&t.caret);
    term_->setBlinkInterval(t.caret_blink);
    // Autowrap off (a row never spills), the caret a bar (blinking unless caret_blink is 0).
    term_->feed(std::string("\x1b[?7l") + (t.caret_blink > 0 ? "\x1b[5 q" : "\x1b[6 q"));
    term_->pending_output.clear();
    invalidatePaint();
}

void UITextArea::setColor(bool on)
{
    color_ = on;
    if (term_ && mode_ == Mode::Log) term_->setIgnoreColors(!on);
    paint_dirty_ = true;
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
    auto_height_ = false;   // an explicit size is kept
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
    if (paint_dirty_ && mode_ != Mode::Log) {
        try {
            paint();
        } catch (const std::exception& e) {
            reportFailure(e);
            return;
        }
    }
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
    if (!editor.hasSelection()) return false;
    out = mcrf::widgets::encode(editor.selectedText());
    return true;
}

bool UITextArea::selectAll()
{
    bool any = false;
    if (mode_ == Mode::Log) any = term_->selectAll();
    else {
        editor.selectAll();
        any = editor.hasSelection();
        paint_dirty_ = true;
    }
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
        mouse_selecting_ = false;
        editor.breakUndoGroup();
        paint_dirty_ = true;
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
            default: return editInput(ev);
        }
    } catch (const std::exception& e) {
        reportFailure(e);
        return InputResult::Failed;
    }
}

int UITextArea::traverseOwned(visitproc visit, void* arg)
{
    MCRF_VISIT(UIDrawable::traverseOwned(visit, arg));
    MCRF_VISIT(mcrf::visit_callable(on_submit, visit, arg));
    MCRF_VISIT(mcrf::visit_callable(on_change, visit, arg));
    return 0;
}

void UITextArea::clearOwned()
{
    UIDrawable::clearOwned();
    on_submit.reset();
    on_change.reset();
}

// =============================================================================================
// Python API: mcrfpy.TextArea (log and document modes) and mcrfpy.TextInput (input mode)
// =============================================================================================

namespace {

using Mode = UITextArea::Mode;
using mcrf::text::Pos;
using mcrf::PyRef;

const char* type_name(const UITextArea* w)
{
    return w->mode() == Mode::Input ? "TextInput" : "TextArea";
}

UITextArea* widget_of(PyObject* self)
{
    auto* o = reinterpret_cast<PyUITextAreaObject*>(self);
    if (!o->data || !o->data->built()) {
        PyErr_Format(PyExc_RuntimeError, "%s is not initialized", Py_TYPE(self)->tp_name);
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

bool need_log(UITextArea* w, const char* member)
{
    if (w->mode() == Mode::Log) return true;
    PyErr_Format(PyExc_AttributeError, "%s needs a log TextArea (log=True)", member);
    return false;
}

bool need_document(UITextArea* w, const char* member)
{
    if (w->mode() != Mode::Log) return true;
    PyErr_Format(PyExc_AttributeError, "%s needs a document TextArea (log=False): a log TextArea is not editable",
                 member);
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

bool to_nonneg_int(PyObject* value, int& out, const char* name)
{
    if (!PyLong_Check(value) || PyBool_Check(value)) {
        PyErr_Format(PyExc_TypeError, "%s must be an int, not %.200s", name, Py_TYPE(value)->tp_name);
        return false;
    }
    if (!mcrf::to_int(value, out, name)) return false;
    if (out < 0) {
        PyErr_Format(PyExc_ValueError, "%s must be >= 0", name);
        return false;
    }
    return true;
}

PyObject* str_of(const std::string& s)
{
    return PyUnicode_DecodeUTF8(s.data(), static_cast<Py_ssize_t>(s.size()), "replace");
}

// A position: TextInput an int (the column), TextArea a (line, col) pair. Past the end clamps
// (as slicing does); negative is a ValueError.
bool to_pos(UITextArea* w, PyObject* value, Pos& out, const char* name)
{
    if (w->mode() == Mode::Input) {
        int col = 0;
        if (!to_nonneg_int(value, col, name)) return false;
        out = {0, col};
        return true;
    }
    if (!(PyTuple_Check(value) || PyList_Check(value)) || PySequence_Size(value) != 2) {
        PyErr_Format(PyExc_TypeError, "%s must be a (line, col) pair of ints", name);
        return false;
    }
    PyRef a(PySequence_GetItem(value, 0)), b(PySequence_GetItem(value, 1));
    if (!a || !b) return false;
    return to_nonneg_int(a.get(), out.line, name) && to_nonneg_int(b.get(), out.col, name);
}

PyObject* pos_of(UITextArea* w, Pos p)
{
    if (w->mode() == Mode::Input) return PyLong_FromLong(p.col);
    return Py_BuildValue("(ii)", p.line, p.col);
}

PyObject* get_callable(const std::unique_ptr<PyCallable>& c)
{
    if (c && !c->isNone()) return Py_NewRef(c->borrow());
    Py_RETURN_NONE;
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

// ---- properties: both types ----

PyObject* get_log(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w) return nullptr;
    return PyBool_FromLong(w->mode() == Mode::Log);
}

PyObject* get_text(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w) return nullptr;
    try {
        return str_of(w->mode() == Mode::Log ? w->logText() : w->text());
    } catch (const std::exception& e) { raise_from(e); return nullptr; }
}

int set_text(PyObject* self, PyObject* value, void*)
{
    auto* w = widget_of(self);
    if (!w || refuse_delete(value, "text")) return -1;
    if (w->mode() == Mode::Log) {
        PyErr_SetString(PyExc_AttributeError, "a log TextArea's text is read-only: use write() and clear()");
        return -1;
    }
    std::string t;
    if (!mcrf::widgets::pyString(value, t, "text")) return -1;
    try {
        w->setText(t);
    } catch (const std::exception& e) { raise_from(e); return -1; }
    return 0;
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
        return PyLong_FromLongLong(w->mode() == Mode::Log ? w->scrollOffset() : w->scrollRow());
    } catch (const std::exception& e) { raise_from(e); return nullptr; }
}

int set_scroll(PyObject* self, PyObject* value, void*)
{
    auto* w = widget_of(self);
    if (!w || refuse_delete(value, "scroll")) return -1;
    if (!PyLong_Check(value) || PyBool_Check(value)) {
        PyErr_Format(PyExc_TypeError, "scroll must be an int, not %.200s", Py_TYPE(value)->tp_name);
        return -1;
    }
    int rows = 0;
    if (!mcrf::to_int(value, rows, "scroll")) return -1;
    try {
        if (w->mode() == Mode::Log) w->setScrollOffset(rows);
        else w->setScrollRow(rows);
    } catch (const std::exception& e) { raise_from(e); return -1; }
    return 0;
}

PyObject* get_scrollback(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w || !need_log(w, "scrollback")) return nullptr;
    return PyLong_FromSize_t(w->scrollback());
}

PyObject* get_follow_tail(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w || !need_log(w, "follow_tail")) return nullptr;
    return PyBool_FromLong(w->follow_tail);
}

int set_follow_tail(PyObject* self, PyObject* value, void*)
{
    auto* w = widget_of(self);
    if (!w || refuse_delete(value, "follow_tail") || !need_log(w, "follow_tail")) return -1;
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

// ---- properties: document and input modes ----

PyObject* get_editable(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w || !need_document(w, "editable")) return nullptr;
    return PyBool_FromLong(w->editable);
}

int set_editable(PyObject* self, PyObject* value, void*)
{
    auto* w = widget_of(self);
    if (!w || refuse_delete(value, "editable") || !need_document(w, "editable")) return -1;
    if (!to_bool(value, w->editable, "editable")) return -1;
    w->documentChanged(false);
    return 0;
}

PyObject* get_wrap(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w || !need_document(w, "wrap")) return nullptr;
    return PyBool_FromLong(w->wrap());
}

int set_wrap(PyObject* self, PyObject* value, void*)
{
    auto* w = widget_of(self);
    if (!w || refuse_delete(value, "wrap") || !need_document(w, "wrap")) return -1;
    bool on = true;
    if (!to_bool(value, on, "wrap")) return -1;
    w->setWrap(on);
    return 0;
}

PyObject* get_cursor(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w || !need_document(w, "cursor")) return nullptr;
    return pos_of(w, w->editor.caret);
}

int set_cursor(PyObject* self, PyObject* value, void*)
{
    auto* w = widget_of(self);
    if (!w || refuse_delete(value, "cursor") || !need_document(w, "cursor")) return -1;
    Pos p;
    if (!to_pos(w, value, p, "cursor")) return -1;
    w->editor.setCaret(p, false);
    w->documentChanged(false);
    return 0;
}

PyObject* get_selection(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w || !need_document(w, "selection")) return nullptr;
    if (!w->editor.hasSelection()) Py_RETURN_NONE;
    const auto [a, b] = w->editor.selection();
    PyRef pa(pos_of(w, a)), pb(pos_of(w, b));
    if (!pa || !pb) return nullptr;
    return PyTuple_Pack(2, pa.get(), pb.get());
}

int set_selection(PyObject* self, PyObject* value, void*)
{
    auto* w = widget_of(self);
    if (!w || refuse_delete(value, "selection") || !need_document(w, "selection")) return -1;
    if (value == Py_None) {
        w->editor.setCaret(w->editor.caret, false);
    } else {
        if (!PyTuple_Check(value) || PyTuple_GET_SIZE(value) != 2) {
            PyErr_SetString(PyExc_TypeError, "selection must be (start, end) or None");
            return -1;
        }
        Pos a, b;
        if (!to_pos(w, PyTuple_GET_ITEM(value, 0), a, "selection start") ||
            !to_pos(w, PyTuple_GET_ITEM(value, 1), b, "selection end"))
            return -1;
        w->editor.select(a, b);
    }
    w->documentChanged(false);
    return 0;
}

PyObject* get_syntax(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w || !need_document(w, "syntax")) return nullptr;
    if (w->syntax().empty()) Py_RETURN_NONE;
    return str_of(w->syntax());
}

bool syntax_from(PyObject* value, std::string& out)
{
    if (value == Py_None) {
        out.clear();
        return true;
    }
    if (!PyUnicode_Check(value)) {
        PyErr_Format(PyExc_TypeError, "syntax must be None or 'python', not %.200s", Py_TYPE(value)->tp_name);
        return false;
    }
    if (!mcrf::widgets::pyString(value, out, "syntax")) return false;
    if (out != "python") {
        PyErr_Format(PyExc_ValueError, "syntax must be None or 'python', not %R", value);
        return false;
    }
    return true;
}

int set_syntax(PyObject* self, PyObject* value, void*)
{
    auto* w = widget_of(self);
    if (!w || refuse_delete(value, "syntax") || !need_document(w, "syntax")) return -1;
    std::string name;
    if (!syntax_from(value, name)) return -1;
    w->setSyntax(name);
    return 0;
}

// TextArea.highlight(text, syntax="python"): the lexer's spans over a whole text.
PyObject* m_highlight(PyObject*, PyObject* args, PyObject* kwds)
{
    static const char* kwlist[] = {"text", "syntax", nullptr};
    PyObject *text_obj = nullptr, *syntax_obj = nullptr;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O|O:highlight", const_cast<char**>(kwlist), &text_obj, &syntax_obj))
        return nullptr;
    std::string text, name = "python";
    if (!mcrf::widgets::pyString(text_obj, text, "text")) return nullptr;
    if (syntax_obj && !syntax_from(syntax_obj, name)) return nullptr;
    if (syntax_obj == Py_None) name.clear();
    PyRef list(PyList_New(0));
    if (!list) return nullptr;
    if (name.empty()) return list.release();
    const std::u32string u = mcrf::widgets::decode(text);
    mcrf::text::LexState st;
    std::vector<mcrf::text::Span> spans;
    size_t line_start = 0;
    while (line_start <= u.size()) {
        size_t nl = u.find(U'\n', line_start);
        if (nl == std::u32string::npos) nl = u.size();
        std::u32string_view line(u.data() + line_start, nl - line_start);
        if (!line.empty() && line.back() == U'\r') line.remove_suffix(1);
        spans.clear();
        st = mcrf::text::lexPythonLine(line, st, spans);
        for (const auto& sp : spans) {
            PyRef item(Py_BuildValue("(nns)", static_cast<Py_ssize_t>(line_start + sp.start),
                                     static_cast<Py_ssize_t>(line_start + sp.end), mcrf::text::tagName(sp.tag)));
            if (!item || PyList_Append(list.get(), item.get()) < 0) return nullptr;
        }
        if (nl == u.size()) break;
        line_start = nl + 1;
    }
    return list.release();
}

PyObject* get_line_count(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w || !need_document(w, "line_count")) return nullptr;
    return PyLong_FromLong(w->editor.doc.lineCount());
}

PyObject* get_on_submit(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w || !need_document(w, "on_submit")) return nullptr;
    return get_callable(w->on_submit);
}

int set_on_submit(PyObject* self, PyObject* value, void*)
{
    auto* w = widget_of(self);
    if (!w || refuse_delete(value, "on_submit") || !need_document(w, "on_submit")) return -1;
    return set_callable(w->on_submit, value, "on_submit") ? 0 : -1;
}

PyObject* get_on_change(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w || !need_document(w, "on_change")) return nullptr;
    return get_callable(w->on_change);
}

int set_on_change(PyObject* self, PyObject* value, void*)
{
    auto* w = widget_of(self);
    if (!w || refuse_delete(value, "on_change") || !need_document(w, "on_change")) return -1;
    return set_callable(w->on_change, value, "on_change") ? 0 : -1;
}

PyObject* get_placeholder(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w) return nullptr;
    return str_of(w->placeholder);
}

int set_placeholder(PyObject* self, PyObject* value, void*)
{
    auto* w = widget_of(self);
    if (!w || refuse_delete(value, "placeholder")) return -1;
    std::string t;
    if (!mcrf::widgets::pyString(value, t, "placeholder")) return -1;
    w->placeholder = t;
    w->documentChanged(false);
    return 0;
}

PyObject* get_history(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w) return nullptr;
    return PyLong_FromSize_t(w->history_limit);
}

int set_history(PyObject* self, PyObject* value, void*)
{
    auto* w = widget_of(self);
    if (!w || refuse_delete(value, "history")) return -1;
    int n = 0;
    if (!to_nonneg_int(value, n, "history")) return -1;
    w->history_limit = static_cast<size_t>(n);
    if (w->history.size() > w->history_limit)
        w->history.erase(w->history.begin(), w->history.begin() + static_cast<long>(w->history.size() - w->history_limit));
    return 0;
}

PyObject* get_history_items(PyObject* self, void*)
{
    auto* w = widget_of(self);
    if (!w) return nullptr;
    PyRef list(PyList_New(0));
    if (!list) return nullptr;
    for (const auto& h : w->history) {
        PyRef item(str_of(h));
        if (!item || PyList_Append(list.get(), item.get()) < 0) return nullptr;
    }
    return list.release();
}

int set_history_items(PyObject* self, PyObject* value, void*)
{
    auto* w = widget_of(self);
    if (!w || refuse_delete(value, "history_items")) return -1;
    PyRef seq(PySequence_Fast(value, "history_items must be a sequence of str"));
    if (!seq) return -1;
    std::vector<std::string> items;
    const Py_ssize_t n = PySequence_Fast_GET_SIZE(seq.get());
    for (Py_ssize_t i = 0; i < n; ++i) {
        std::string s;
        if (!mcrf::widgets::pyString(PySequence_Fast_GET_ITEM(seq.get(), i), s, "history_items item")) return -1;
        const std::u32string u = mcrf::widgets::decode(s);
        if (mcrf::text::hasForbiddenControl(u) || u.find_first_of(U"\r\n") != std::u32string::npos) {
            PyErr_SetString(PyExc_ValueError, "a history item is one line of text with no control characters");
            return -1;
        }
        items.push_back(std::move(s));
    }
    if (items.size() > w->history_limit)
        items.erase(items.begin(), items.begin() + static_cast<long>(items.size() - w->history_limit));
    w->history = std::move(items);
    return 0;
}

// ---- methods ----

PyObject* m_write(PyObject* self, PyObject* arg)
{
    auto* w = widget_of(self);
    if (!w || !need_log(w, "write()")) return nullptr;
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
        if (w->mode() == Mode::Log) w->clearLog();
        else w->setText("");
    } catch (const std::exception& e) { raise_from(e); return nullptr; }
    Py_RETURN_NONE;
}

PyObject* m_insert(PyObject* self, PyObject* arg)
{
    auto* w = widget_of(self);
    if (!w || !need_document(w, "insert()")) return nullptr;
    std::string t;
    if (!mcrf::widgets::pyString(arg, t, "insert() argument")) return nullptr;
    try {
        w->insert(t);
    } catch (const std::exception& e) { raise_from(e); return nullptr; }
    Py_RETURN_NONE;
}

PyObject* m_select(PyObject* self, PyObject* args)
{
    auto* w = widget_of(self);
    if (!w || !need_document(w, "select()")) return nullptr;
    PyObject *a_obj = nullptr, *b_obj = nullptr;
    if (!PyArg_ParseTuple(args, "OO:select", &a_obj, &b_obj)) return nullptr;
    Pos a, b;
    if (!to_pos(w, a_obj, a, "start") || !to_pos(w, b_obj, b, "end")) return nullptr;
    w->editor.select(a, b);
    w->documentChanged(false);
    Py_RETURN_NONE;
}

template <bool (UITextArea::*Fn)()>
PyObject* m_bool_action(PyObject* self, PyObject*)
{
    auto* w = widget_of(self);
    if (!w || !need_document(w, "this method")) return nullptr;
    try {
        return PyBool_FromLong((w->*Fn)());
    } catch (const std::exception& e) { raise_from(e); return nullptr; }
}

PyObject* m_scroll_to(PyObject* self, PyObject* arg)
{
    auto* w = widget_of(self);
    if (!w || !need_document(w, "scroll_to()")) return nullptr;
    int line = 0;
    if (!to_nonneg_int(arg, line, "line")) return nullptr;
    w->scrollToLine(line);
    Py_RETURN_NONE;
}

// ---- construction: the keyword arguments every drawable takes ----

struct DrawableArgs {
    PyObject* click = nullptr;
    int visible = 1;
    double opacity = 1.0;
    int z_index = 0;
    const char* name = nullptr;
    PyObject* align = nullptr;
    double margin = 0.0, horiz_margin = -1.0, vert_margin = -1.0;
    PyObject* parent = nullptr;
};

bool apply_common(UITextArea* d, const DrawableArgs& k, PyObject* pos_obj, PyObject* args, PyObject* kwds,
                  const char** kwlist)
{
    if (!mcrf::require_finite(k.opacity, "opacity") || !mcrf::require_finite(k.margin, "margin") ||
        !mcrf::require_finite(k.horiz_margin, "horiz_margin") || !mcrf::require_finite(k.vert_margin, "vert_margin"))
        return false;
    if (pos_obj && pos_obj != Py_None) {
        sf::Vector2f p;
        if (!mcrf::to_vector2f(pos_obj, p, "pos")) return false;
        d->position = p;
    }
    if (k.click && k.click != Py_None) {
        if (!PyCallable_Check(k.click)) {
            PyErr_SetString(PyExc_TypeError, "on_click must be callable");
            return false;
        }
        d->click_register(k.click);
    }
    d->visible = k.visible != 0;
    d->assignOpacity(static_cast<float>(k.opacity));
    d->initZIndex(k.z_index, args, kwds, kwlist);
    if (k.name) d->name = k.name;
    return true;
}

bool parse_size(PyObject* size_obj, sf::Vector2f& out)
{
    if (!mcrf::to_vector2f(size_obj, out, "size")) return false;
    if (out.x < 0 || out.y < 0) {
        PyErr_SetString(PyExc_ValueError, "size must not be negative");
        return false;
    }
    return true;
}

bool given(PyObject* o) { return o != nullptr; }

}  // namespace

typedef PyUITextAreaObject PyObjectType;

#define MCRF_TEXT_COMMON_GETSETTERS \
    {"selected_text", get_selected_text, nullptr, \
     MCRF_PROPERTY(selected_text, "The selected text (str, read-only); '' when nothing is selected."), nullptr}, \
    {"theme", get_theme, set_theme, \
     MCRF_PROPERTY(theme, "This widget's own theme (Theme | None). None uses the global mcrfpy.theme."), nullptr}, \
    {"font", get_font, set_font, \
     MCRF_PROPERTY(font, "Font override (Font | None). None uses the theme's font."), nullptr}, \
    {"font_size", get_font_size, set_font_size, \
     MCRF_PROPERTY(font_size, "Text size override in pixels (int | None). None uses the theme's."), nullptr}, \
    {"cell_size", get_cell_size, nullptr, \
     MCRF_PROPERTY(cell_size, "Size of one character cell in pixels (Vector, read-only). The cells start " \
                              "theme.padding pixels inside the top-left corner."), nullptr}, \
    {"editable", get_editable, set_editable, \
     MCRF_PROPERTY(editable, "Whether the user can edit the text (bool). False: no caret, no edits; " \
                             "selecting and copying still work, and the text property still sets it."), nullptr}, \
    {"on_submit", get_on_submit, set_on_submit, \
     MCRF_PROPERTY(on_submit, "Called as on_submit(text) on Enter (TextArea: Ctrl+Enter, Cmd+Enter on macOS) " \
                              "(callable | None). A truthy return accepts (a TextInput then records the text in " \
                              "its history and clears); falsy refuses and the text stays."), nullptr}, \
    {"on_change", get_on_change, set_on_change, \
     MCRF_PROPERTY(on_change, "Called as on_change() after every change of the text, made by the user or the " \
                              "program (callable | None). Its return is not read; a change it makes itself does " \
                              "not call it again."), nullptr}

PyGetSetDef UITextArea::getsetters[] = {
    MCRF_WIDGET_GETSETTERS(UITEXTAREA, "TextArea"),
    MCRF_TEXT_COMMON_GETSETTERS,
    {"log", get_log, nullptr,
     MCRF_PROPERTY(log, "Whether this is a scrollback (bool, read-only). Fixed at construction."), nullptr},
    {"text", get_text, set_text,
     MCRF_PROPERTY(text, "The text (str). Document mode: writable; lines are separated by \\n, and the undo "
                         "history is cleared. Log mode: the screen and the history as plain text, read-only "
                         "(write() appends, clear() empties)."), nullptr},
    {"scroll", get_scroll, set_scroll,
     MCRF_PROPERTY(scroll, "How far the view is scrolled (int, clamped). Log mode: rows scrolled back into the "
                           "history, 0 shows the newest output. Document mode: the first visible row."), nullptr},
    {"scrollback", get_scrollback, nullptr,
     MCRF_PROPERTY(scrollback, "Log mode: lines of history kept (int, read-only; approximate)."), nullptr},
    {"follow_tail", get_follow_tail, set_follow_tail,
     MCRF_PROPERTY(follow_tail, "Log mode: while the view is at the bottom, new output scrolls it along (bool). "
                                "Output while scrolled back never moves the view; scrolling back to the bottom "
                                "follows again. False keeps the view where it is."), nullptr},
    {"color", get_color, set_color,
     MCRF_PROPERTY(color, "Draw colours (bool). False draws every cell in the default colours; the colours "
                          "are kept, so True restores them."), nullptr},
    {"wrap", get_wrap, set_wrap,
     MCRF_PROPERTY(wrap, "Document mode: wrap long lines at the width, at spaces where possible (bool). False "
                         "scrolls horizontally to keep the caret in view."), nullptr},
    {"cursor", get_cursor, set_cursor,
     MCRF_PROPERTY(cursor, "Document mode: the caret as (line, col), in code points (tuple[int, int]). Setting "
                           "it clears the selection; past the end clamps."), nullptr},
    {"selection", get_selection, set_selection,
     MCRF_PROPERTY(selection, "Document mode: the selected range as ((line, col), (line, col)), start first, "
                              "or None (tuple | None). Setting (anchor, caret) selects; None clears."), nullptr},
    {"line_count", get_line_count, nullptr,
     MCRF_PROPERTY(line_count, "Document mode: number of lines (int, read-only)."), nullptr},
    {"syntax", get_syntax, set_syntax,
     MCRF_PROPERTY(syntax, "Document mode: syntax colours, None (plain text) or 'python' (str | None). The "
                           "colours are theme.syntax_*, read live; keywords and defined names draw bold. "
                           "color=False draws plain text too."), nullptr},
    {NULL}
};

PyGetSetDef UITextArea::inputGetsetters[] = {
    MCRF_WIDGET_GETSETTERS(UITEXTINPUT, "TextInput"),
    MCRF_TEXT_COMMON_GETSETTERS,
    {"text", get_text, set_text,
     MCRF_PROPERTY(text, "The text (str, one line). Setting it clears the undo history; \\n raises ValueError."),
     nullptr},
    {"cursor", get_cursor, set_cursor,
     MCRF_PROPERTY(cursor, "The caret's column, in code points (int). Setting it clears the selection; past "
                           "the end clamps."), nullptr},
    {"selection", get_selection, set_selection,
     MCRF_PROPERTY(selection, "The selected range as (start, end), start first, or None (tuple[int, int] | "
                              "None). Setting (anchor, caret) selects; None clears."), nullptr},
    {"placeholder", get_placeholder, set_placeholder,
     MCRF_PROPERTY(placeholder, "Text drawn in theme.text_muted while the input is empty (str)."), nullptr},
    {"history", get_history, set_history,
     MCRF_PROPERTY(history, "How many submitted lines Up/Down can recall (int; 0: no history)."), nullptr},
    {"history_items", get_history_items, set_history_items,
     MCRF_PROPERTY(history_items, "The recalled lines, oldest first (list[str]). Accepted submits are added; "
                                  "assigning replaces them (the newest `history` are kept)."), nullptr},
    {NULL}
};

#define MCRF_TEXT_COMMON_METHODS(TYPE) \
    {"copy", (PyCFunction)m_copy, METH_NOARGS, \
     MCRF_METHOD(TYPE, copy, \
         MCRF_SIG("()", "bool"), \
         MCRF_DESC("Copy the selection to the clipboard (mcrfpy.clipboard)."), \
         MCRF_RETURNS("True if something was copied, False when nothing is selected") \
         MCRF_RAISES("RuntimeError", "If the clipboard refuses") \
     )}, \
    {"select_all", (PyCFunction)m_select_all, METH_NOARGS, \
     MCRF_METHOD(TYPE, select_all, \
         MCRF_SIG("()", "None"), \
         MCRF_DESC("Select all the text.") \
     )}, \
    {"clear", (PyCFunction)m_clear, METH_NOARGS, \
     MCRF_METHOD(TYPE, clear, \
         MCRF_SIG("()", "None"), \
         MCRF_DESC("Remove all the text (a document's undo history too).") \
     )}, \
    {"insert", (PyCFunction)m_insert, METH_O, \
     MCRF_METHOD(TYPE, insert, \
         MCRF_SIG("(text: str)", "None"), \
         MCRF_DESC("Insert text at the caret, replacing the selection; one undo step. Works when not editable."), \
         MCRF_ARGS_START \
         MCRF_ARG("text", "Text; no control characters but tab and newline (a TextInput: no newline)") \
         MCRF_RAISES("ValueError", "For a control character, or a newline in a TextInput") \
     )}, \
    {"cut", (PyCFunction)m_bool_action<&UITextArea::cut>, METH_NOARGS, \
     MCRF_METHOD(TYPE, cut, \
         MCRF_SIG("()", "bool"), \
         MCRF_DESC("Copy the selection to the clipboard and delete it."), \
         MCRF_RETURNS("True if something was cut; False with no selection or when not editable") \
     )}, \
    {"paste", (PyCFunction)m_bool_action<&UITextArea::paste>, METH_NOARGS, \
     MCRF_METHOD(TYPE, paste, \
         MCRF_SIG("()", "bool"), \
         MCRF_DESC("Insert the clipboard's text at the caret, replacing the selection. Control characters " \
                   "are dropped (a TextInput's newlines become spaces)."), \
         MCRF_RETURNS("True if the text changed; False when not editable") \
     )}, \
    {"undo", (PyCFunction)m_bool_action<&UITextArea::undo>, METH_NOARGS, \
     MCRF_METHOD(TYPE, undo, \
         MCRF_SIG("()", "bool"), \
         MCRF_DESC("Undo the last edit (typed text is undone a word at a time)."), \
         MCRF_RETURNS("True if something was undone") \
     )}, \
    {"redo", (PyCFunction)m_bool_action<&UITextArea::redo>, METH_NOARGS, \
     MCRF_METHOD(TYPE, redo, \
         MCRF_SIG("()", "bool"), \
         MCRF_DESC("Redo the last undone edit."), \
         MCRF_RETURNS("True if something was redone") \
     )}

PyMethodDef UITextArea::methods[] = {
    UIDRAWABLE_METHODS,
    MCRF_TEXT_COMMON_METHODS(TextArea),
    {"write", (PyCFunction)m_write, METH_O,
     MCRF_METHOD(TextArea, write,
         MCRF_SIG("(text: str | bytes)", "None"),
         MCRF_DESC("Log mode: append output. ANSI escape sequences are interpreted (colours, bold, cursor "
                   "motion, clears); a lone \\n starts a new line; a lone \\r returns to the line's start."),
         MCRF_ARGS_START
         MCRF_ARG("text", "Text (UTF-8 encoded) or bytes")
         MCRF_RAISES("AttributeError", "On a document TextArea")
     )},
    {"select", (PyCFunction)m_select, METH_VARARGS,
     MCRF_METHOD(TextArea, select,
         MCRF_SIG("(start: tuple[int, int], end: tuple[int, int])", "None"),
         MCRF_DESC("Document mode: select from start (the anchor) to end (the caret), as (line, col)."),
         MCRF_ARGS_START
         MCRF_ARG("start", "The anchor (line, col); past the end clamps")
         MCRF_ARG("end", "The caret (line, col)")
     )},
    {"highlight", (PyCFunction)m_highlight, METH_VARARGS | METH_KEYWORDS | METH_STATIC,
     MCRF_METHOD(TextArea, highlight,
         MCRF_SIG("(text: str, syntax: str | None = 'python')", "list[tuple[int, int, str]]"),
         MCRF_DESC("The syntax colouring an editor with this syntax draws, as spans over the text: (start, "
                   "end, tag), end exclusive, in code points (a newline counts one). Tags are "
                   "_colorize.Syntax's: keyword, keyword_constant, soft_keyword, builtin, definition, string, "
                   "number, comment, op."),
         MCRF_ARGS_START
         MCRF_ARG("text", "Source text")
         MCRF_ARG("syntax", "'python', or None (no spans)")
         MCRF_RETURNS("The spans, in order, not overlapping")
         MCRF_RAISES("ValueError", "For an unknown syntax")
     )},
    {"scroll_to", (PyCFunction)m_scroll_to, METH_O,
     MCRF_METHOD(TextArea, scroll_to,
         MCRF_SIG("(line: int)", "None"),
         MCRF_DESC("Document mode: scroll so that the line is the first visible one (as far as possible)."),
         MCRF_ARGS_START
         MCRF_ARG("line", "Line number from 0")
     )},
    {NULL}
};

PyMethodDef UITextArea::inputMethods[] = {
    UIDRAWABLE_METHODS,
    MCRF_TEXT_COMMON_METHODS(TextInput),
    {"select", (PyCFunction)m_select, METH_VARARGS,
     MCRF_METHOD(TextInput, select,
         MCRF_SIG("(start: int, end: int)", "None"),
         MCRF_DESC("Select from start (the anchor) to end (the caret), columns in code points."),
         MCRF_ARGS_START
         MCRF_ARG("start", "The anchor; past the end clamps")
         MCRF_ARG("end", "The caret")
     )},
    {NULL}
};

PyObject* UITextArea::repr(PyUITextAreaObject* self)
{
    std::ostringstream ss;
    auto& d = self->data;
    if (!d) {
        ss << "<" << Py_TYPE(self)->tp_name << " (invalid internal object)>";
    } else {
        ss << "<" << type_name(d.get()) << (d->mode() == Mode::Log ? " log" : "") << " pos=(" << d->position.x
           << ", " << d->position.y << ") size=(" << d->size_.x << ", " << d->size_.y << ")";
        if (d->built()) {
            ss << " cells=" << d->columns() << "x" << d->rows();
            if (d->mode() != Mode::Log) ss << " lines=" << d->editor.doc.lineCount();
        }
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
    PyObject *editable_obj = nullptr, *wrap_obj = nullptr, *syntax_obj = nullptr, *color_obj = nullptr, *scrollback_obj = nullptr,
             *follow_obj = nullptr, *submit_obj = nullptr, *change_obj = nullptr, *theme_obj = nullptr,
             *font_obj = nullptr, *font_size_obj = nullptr;
    DrawableArgs k;
    static const char* kwlist[] = {
        "pos", "size", "log", "text", "editable", "wrap", "syntax", "color", "scrollback", "follow_tail",
        "on_submit", "on_change", "theme", "font", "font_size", "on_click", "visible", "opacity", "z_index", "name", "align",
        "margin", "horiz_margin", "vert_margin", "parent", nullptr};
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OOOOOOOOOOOOOOOOpdizOdddO", const_cast<char**>(kwlist),
                                     &pos_obj, &size_obj, &log_obj, &text_obj, &editable_obj, &wrap_obj,
                                     &syntax_obj, &color_obj, &scrollback_obj, &follow_obj, &submit_obj, &change_obj,
                                     &theme_obj, &font_obj, &font_size_obj, &k.click, &k.visible, &k.opacity,
                                     &k.z_index, &k.name, &k.align, &k.margin, &k.horiz_margin, &k.vert_margin,
                                     &k.parent))
        return -1;

    auto& d = self->data;
    bool log = false;
    if (log_obj && !to_bool(log_obj, log, "log")) return -1;
    d->mode_ = log ? Mode::Log : Mode::Document;
    // A keyword of the other mode is a mistake, not a default.
    if (log && (given(editable_obj) || given(wrap_obj) || given(syntax_obj) || given(submit_obj) || given(change_obj))) {
        PyErr_SetString(PyExc_TypeError, "editable, wrap, syntax, on_submit and on_change need log=False");
        return -1;
    }
    if (!log && (given(scrollback_obj) || given(follow_obj))) {
        PyErr_SetString(PyExc_TypeError, "scrollback and follow_tail need log=True");
        return -1;
    }
    if (scrollback_obj) {
        int sb = 0;
        if (!to_nonneg_int(scrollback_obj, sb, "scrollback")) return -1;
        d->scrollback_ = static_cast<size_t>(sb);
    }
    if (size_obj && size_obj != Py_None && !parse_size(size_obj, d->size_)) return -1;
    if (follow_obj && !to_bool(follow_obj, d->follow_tail, "follow_tail")) return -1;
    if (color_obj && !to_bool(color_obj, d->color_, "color")) return -1;
    if (editable_obj && !to_bool(editable_obj, d->editable, "editable")) return -1;
    if (wrap_obj && !to_bool(wrap_obj, d->wrap_, "wrap")) return -1;
    std::string syntax;
    if (syntax_obj && !syntax_from(syntax_obj, syntax)) return -1;
    if (submit_obj && !set_callable(d->on_submit, submit_obj, "on_submit")) return -1;
    if (change_obj && !set_callable(d->on_change, change_obj, "on_change")) return -1;
    if (!mcrf::widgets::themeFromPython(theme_obj, d->own_theme)) return -1;
    if (!mcrf::widgets::fontFromPython(font_obj, d->font_choice)) return -1;
    if (!mcrf::widgets::fontSizeFromPython(font_size_obj, d->font_choice)) return -1;
    std::string text;
    if (text_obj && !mcrf::widgets::pyString(text_obj, text, "text")) return -1;
    if (!apply_common(d.get(), k, pos_obj, args, kwds, kwlist)) return -1;
    UIDRAWABLE_PROCESS_ALIGNMENT(d, k.align, k.margin, k.horiz_margin, k.vert_margin);

    try {
        if (!log) {
            // The initial text is set before anyone can observe a change: on_change is not called.
            const std::u32string t = mcrf::widgets::decode(text);
            if (mcrf::text::hasForbiddenControl(t))
                throw std::invalid_argument("text may hold no control characters but \\t, \\n and \\r");
            d->editor.setText(mcrf::text::sanitize(t, false));
            d->editor.setCaret({0, 0}, false);
            d->setSyntax(syntax);
        }
        d->build(d);
        if (log && !text.empty()) d->write(text);
    } catch (const std::exception& e) {
        raise_from(e);
        return -1;
    }

    if (mcrf::register_wrapper(d->serial_number, (PyObject*)self) < 0) return -1;
    d->is_python_subclass = (PyObject*)Py_TYPE(self) != (PyObject*)&mcrfpydef::PyUITextAreaType;
    UIDRAWABLE_ATTACH_TO_PARENT(k.parent, self);
    return 0;
}

int UITextArea::initInput(PyUITextAreaObject* self, PyObject* args, PyObject* kwds)
{
    if (self->data && self->data->built()) {
        PyErr_SetString(PyExc_RuntimeError, "a TextInput cannot be initialized twice");
        return -1;
    }
    PyObject *pos_obj = nullptr, *size_obj = nullptr, *text_obj = nullptr, *placeholder_obj = nullptr,
             *history_obj = nullptr, *submit_obj = nullptr, *change_obj = nullptr, *editable_obj = nullptr,
             *theme_obj = nullptr, *font_obj = nullptr, *font_size_obj = nullptr;
    DrawableArgs k;
    static const char* kwlist[] = {
        "pos", "size", "text", "placeholder", "history", "on_submit", "on_change", "editable", "theme", "font",
        "font_size", "on_click", "visible", "opacity", "z_index", "name", "align", "margin", "horiz_margin",
        "vert_margin", "parent", nullptr};
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OOOOOOOOOOOOpdizOdddO", const_cast<char**>(kwlist),
                                     &pos_obj, &size_obj, &text_obj, &placeholder_obj, &history_obj, &submit_obj,
                                     &change_obj, &editable_obj, &theme_obj, &font_obj, &font_size_obj, &k.click,
                                     &k.visible, &k.opacity, &k.z_index, &k.name, &k.align, &k.margin,
                                     &k.horiz_margin, &k.vert_margin, &k.parent))
        return -1;
    auto& d = self->data;
    d->mode_ = Mode::Input;
    if (size_obj && size_obj != Py_None) {
        if (!parse_size(size_obj, d->size_)) return -1;
        d->auto_height_ = false;
    } else {
        d->size_ = {240.f, 0.f};
        d->auto_height_ = true;   // one row of the font, plus the padding
    }
    if (history_obj) {
        int n = 0;
        if (!to_nonneg_int(history_obj, n, "history")) return -1;
        d->history_limit = static_cast<size_t>(n);
    }
    if (placeholder_obj && !mcrf::widgets::pyString(placeholder_obj, d->placeholder, "placeholder")) return -1;
    if (editable_obj && !to_bool(editable_obj, d->editable, "editable")) return -1;
    if (submit_obj && !set_callable(d->on_submit, submit_obj, "on_submit")) return -1;
    if (change_obj && !set_callable(d->on_change, change_obj, "on_change")) return -1;
    if (!mcrf::widgets::themeFromPython(theme_obj, d->own_theme)) return -1;
    if (!mcrf::widgets::fontFromPython(font_obj, d->font_choice)) return -1;
    if (!mcrf::widgets::fontSizeFromPython(font_size_obj, d->font_choice)) return -1;
    std::string text;
    if (text_obj && !mcrf::widgets::pyString(text_obj, text, "text")) return -1;
    if (!apply_common(d.get(), k, pos_obj, args, kwds, kwlist)) return -1;
    UIDRAWABLE_PROCESS_ALIGNMENT(d, k.align, k.margin, k.horiz_margin, k.vert_margin);
    try {
        const std::u32string t = mcrf::widgets::decode(text);
        if (mcrf::text::hasForbiddenControl(t) || t.find_first_of(U"\r\n") != std::u32string::npos)
            throw std::invalid_argument("a TextInput's text is one line with no control characters");
        d->editor.single_line = true;
        d->editor.setText(t);   // the caret at the end
        d->build(d);
    } catch (const std::exception& e) {
        raise_from(e);
        return -1;
    }
    if (mcrf::register_wrapper(d->serial_number, (PyObject*)self) < 0) return -1;
    d->is_python_subclass = (PyObject*)Py_TYPE(self) != (PyObject*)&mcrfpydef::PyUITextInputType;
    UIDRAWABLE_ATTACH_TO_PARENT(k.parent, self);
    return 0;
}
