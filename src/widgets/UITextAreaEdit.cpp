// #730 (plan-730 §3.3): document and input modes of UITextArea: layout, surface painting, the
// caret and the selection, editing keys, the mouse, undo, history and submit. The document is
// mcrf::text::Editor; the terminal is only the surface it is painted on.
#include "widgets/UITextArea.h"
#include "Clipboard.h"
#include "McRFPy_API.h"
#include "PyWrap.h"
#include "TerminalLayer.h"
#include "TerminalWriter.h"
#include "Theme.h"
#include "UIGridView.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

using mcrf::InputKind;
using mcrf::InputResult;
using mcrf::text::Pos;
using mcrf::PyRef;

namespace {

constexpr int kTabWidth = 4;

// The cell column after `cp` drawn at column x (x counts from the start of the visual row; a tab
// advances to the next multiple of four).
int advanceX(int x, char32_t cp)
{
    if (cp == U'\t') return x + kTabWidth - x % kTabWidth;
    return x + mcrf::widgets::cellWidth(cp);
}

std::u32string decodeText(const std::string& utf8) { return mcrf::widgets::decode(utf8); }

}  // namespace

// ---- the document from outside -------------------------------------------------------------

void UITextArea::setText(const std::string& utf8)
{
    const std::u32string t = decodeText(utf8);
    if (mcrf::text::hasForbiddenControl(t))
        throw std::invalid_argument("text may hold no control characters but \\t, \\n and \\r");
    if (mode_ == Mode::Input && t.find_first_of(U"\r\n") != std::u32string::npos)
        throw std::invalid_argument("a TextInput's text is one line: it may hold no \\n or \\r");
    const bool same = editor.doc.text() == mcrf::text::sanitize(t, false);
    editor.setText(mcrf::text::sanitize(t, false));
    history_pos_ = -1;
    documentChanged(!same);
}

std::string UITextArea::text() const
{
    return mcrf::widgets::encode(editor.doc.text());
}

void UITextArea::insert(const std::string& utf8)
{
    const std::u32string t = decodeText(utf8);
    if (mcrf::text::hasForbiddenControl(t))
        throw std::invalid_argument("text may hold no control characters but \\t, \\n and \\r");
    if (mode_ == Mode::Input && t.find_first_of(U"\r\n") != std::u32string::npos)
        throw std::invalid_argument("a TextInput's text is one line: it may hold no \\n or \\r");
    const bool changed_text = editor.replaceSelection(mcrf::text::sanitize(t, false), false);
    editor.breakUndoGroup();
    documentChanged(changed_text);
}

void UITextArea::documentChanged(bool text_changed)
{
    pref_x_ = -1;
    if (text_changed) changed();
    else {
        ensureCaretVisible();
        paint_dirty_ = true;
        markDirty();
    }
}

void UITextArea::changed()
{
    relayout();
    ensureCaretVisible();
    paint_dirty_ = true;
    markDirty();
    if (in_change_) return;   // a change made by on_change itself does not call it again
    in_change_ = true;
    if (on_change && !on_change->isNone()) {
        mcrf::widgets::callIgnoringResult(on_change->borrow(), nullptr, "TextArea on_change");
    } else if (change_hook) {
        change_hook();
    }
    in_change_ = false;
}

void UITextArea::setWrap(bool on)
{
    if (wrap_ == on) return;
    wrap_ = on;
    hscroll_ = 0;
    relayout();
    ensureCaretVisible();
    paint_dirty_ = true;
    markDirty();
}

bool UITextArea::undo()
{
    if (!editable || !editor.undo()) return false;
    changed();
    return true;
}

bool UITextArea::redo()
{
    if (!editable || !editor.redo()) return false;
    changed();
    return true;
}

bool UITextArea::cut()
{
    if (!editable || !editor.hasSelection()) return false;
    if (!copy()) return false;
    editor.replaceSelection(U"", false);
    changed();
    return true;
}

bool UITextArea::paste()
{
    if (!editable) return false;
    std::string s;
    std::string err;
    const auto st = mcrf::clipboard::get(s, &err);
    if (st == mcrf::clipboard::Status::NoEngine) throw std::runtime_error("clipboard: no engine");
    if (st != mcrf::clipboard::Status::Ok) throw std::runtime_error("clipboard: " + err);
    // What a user pastes is cleaned up, not refused: controls dropped, a TextInput's newlines
    // become spaces.
    const std::u32string t = mcrf::text::sanitize(decodeText(s), mode_ == Mode::Input);
    if (t.empty() && !editor.hasSelection()) return false;
    editor.replaceSelection(t, false);
    editor.breakUndoGroup();
    changed();
    return true;
}

// ---- syntax --------------------------------------------------------------------------------

void UITextArea::setSyntax(const std::string& name)
{
    if (!name.empty() && name != "python")
        throw std::invalid_argument("syntax must be None or 'python', not '" + name + "'");
    syntax_ = name;
    editor.doc.takeEdits();
    lex_.assign(syntax_.empty() ? 0 : static_cast<size_t>(editor.doc.lineCount()), LexLine{});
    lex_valid_ = 0;
    paint_dirty_ = true;
    markDirty();
}

void UITextArea::syncEdits()
{
    auto edits = editor.doc.takeEdits();
    if (syntax_.empty()) return;
    for (const auto& e : edits) {
        if (e.removed < 0 || e.line + e.removed > static_cast<int>(lex_.size())) {
            lex_.assign(static_cast<size_t>(editor.doc.lineCount()), LexLine{});   // replaced wholesale
            lex_valid_ = 0;
            continue;
        }
        lex_.erase(lex_.begin() + e.line, lex_.begin() + e.line + e.removed);
        lex_.insert(lex_.begin() + e.line, static_cast<size_t>(e.added), LexLine{});
        lex_valid_ = std::min(lex_valid_, e.line);
    }
    if (static_cast<int>(lex_.size()) != editor.doc.lineCount()) {
        lex_.assign(static_cast<size_t>(editor.doc.lineCount()), LexLine{});
        lex_valid_ = 0;
    }
}

const std::vector<mcrf::text::Span>& UITextArea::syntaxSpans(int line)
{
    static const std::vector<mcrf::text::Span> none;
    if (syntax_.empty()) return none;
    syncEdits();
    if (line < 0 || line >= static_cast<int>(lex_.size())) return none;
    for (int i = lex_valid_; i <= line; ++i) {
        LexLine& L = lex_[static_cast<size_t>(i)];
        const mcrf::text::LexState in = i == 0 ? mcrf::text::LexState{} : lex_[static_cast<size_t>(i - 1)].out;
        if (!L.valid || L.in != in) {
            L.spans.clear();
            L.in = in;
            L.out = mcrf::text::lexPythonLine(editor.doc.line(i), in, L.spans);
            L.valid = true;
        }
        lex_valid_ = i + 1;
    }
    return lex_[static_cast<size_t>(line)].spans;
}

// ---- layout --------------------------------------------------------------------------------

void UITextArea::relayout()
{
    syncEdits();
    const int cols = std::max(1, columns());
    const bool w = wrap_ && mode_ == Mode::Document;
    if (laid_gen_ == editor.doc.generation() && laid_cols_ == cols && laid_wrap_ == w) return;
    rows_.clear();
    for (int l = 0; l < editor.doc.lineCount(); ++l) {
        const std::u32string& line = editor.doc.line(l);
        const int n = static_cast<int>(line.size());
        if (!w) {
            rows_.push_back({l, 0, n});
            continue;
        }
        int start = 0;
        while (true) {
            int x = 0, i = start, brk = -1;
            while (i < n) {
                const int nx = advanceX(x, line[static_cast<size_t>(i)]);
                if (nx > cols && i > start) break;
                x = nx;
                if (line[static_cast<size_t>(i)] == U' ') brk = i + 1;
                ++i;
            }
            if (i >= n) {
                rows_.push_back({l, start, n});
                // A last row that fills the width leaves the caret at its end no cell: give it
                // an empty row of its own.
                if (x >= cols) rows_.push_back({l, n, n});
                break;
            }
            const int end = brk > start ? brk : i;   // at the last space, else mid-word
            rows_.push_back({l, start, end});
            start = end;
        }
    }
    laid_gen_ = editor.doc.generation();
    laid_cols_ = cols;
    laid_wrap_ = w;
    const int max_top = std::max(0, static_cast<int>(rows_.size()) - std::max(1, rows()));
    top_row_ = std::clamp(top_row_, 0, max_top);
}

int UITextArea::visualRowCount()
{
    relayout();
    return static_cast<int>(rows_.size());
}

int UITextArea::rowOf(Pos p) const
{
    // The first row of p's line, then forward while p is past the row (a position at a row's
    // end belongs to the next row of the same line, if there is one).
    auto it = std::lower_bound(rows_.begin(), rows_.end(), p.line,
                               [](const VRow& r, int line) { return r.line < line; });
    int r = static_cast<int>(it - rows_.begin());
    while (r + 1 < static_cast<int>(rows_.size()) && rows_[static_cast<size_t>(r + 1)].line == p.line &&
           p.col >= rows_[static_cast<size_t>(r)].end)
        ++r;
    return std::min(r, static_cast<int>(rows_.size()) - 1);
}

int UITextArea::xOf(Pos p) const
{
    const VRow& row = rows_[static_cast<size_t>(rowOf(p))];
    const std::u32string& line = editor.doc.line(row.line);
    int x = 0;
    for (int i = row.start; i < p.col && i < row.end; ++i) x = advanceX(x, line[static_cast<size_t>(i)]);
    return x;
}

Pos UITextArea::posAtRow(int vrow, int x) const
{
    vrow = std::clamp(vrow, 0, static_cast<int>(rows_.size()) - 1);
    const VRow& row = rows_[static_cast<size_t>(vrow)];
    const std::u32string& line = editor.doc.line(row.line);
    const bool last_of_line = vrow + 1 >= static_cast<int>(rows_.size()) ||
                              rows_[static_cast<size_t>(vrow + 1)].line != row.line;
    int cx = 0;
    for (int i = row.start; i < row.end; ++i) {
        const int nx = advanceX(cx, line[static_cast<size_t>(i)]);
        if (x < (cx + nx + 1) / 2) return {row.line, i};   // nearer the left edge of the glyph
        cx = nx;
    }
    // Past the row's end: its end, except on a wrapped row, whose end is the next row's start.
    if (!last_of_line && row.end > row.start) return {row.line, row.end - 1};
    return {row.line, row.end};
}

Pos UITextArea::posAtCell(sf::Vector2f cell) const
{
    const int vrow = top_row_ + static_cast<int>(std::floor(cell.y));
    const int x = static_cast<int>(std::floor(cell.x + 0.5f)) + (wrap_ && mode_ == Mode::Document ? 0 : hscroll_);
    return posAtRow(vrow, std::max(0, x));
}

void UITextArea::ensureCaretVisible()
{
    relayout();
    if (rows_.empty()) return;
    const int r = rowOf(editor.caret);
    const int h = std::max(1, rows());
    if (r < top_row_) top_row_ = r;
    else if (r >= top_row_ + h) top_row_ = r - h + 1;
    const int max_top = std::max(0, static_cast<int>(rows_.size()) - h);
    top_row_ = std::clamp(top_row_, 0, max_top);
    if (!(wrap_ && mode_ == Mode::Document)) {
        const int x = xOf(editor.caret);
        const int w = std::max(1, columns());
        if (x < hscroll_) hscroll_ = std::max(0, x - w / 4);
        else if (x >= hscroll_ + w) hscroll_ = x - w + 1 + w / 4;
        if (x < hscroll_ || x >= hscroll_ + w) hscroll_ = std::max(0, x - w + 1);
    }
}

void UITextArea::setScrollRow(int row)
{
    relayout();
    const int max_top = std::max(0, static_cast<int>(rows_.size()) - std::max(1, rows()));
    top_row_ = std::clamp(row, 0, max_top);
    paint_dirty_ = true;
    markDirty();
}

void UITextArea::scrollToLine(int line)
{
    relayout();
    line = std::clamp(line, 0, editor.doc.lineCount() - 1);
    setScrollRow(rowOf({line, 0}));
}

// ---- painting ------------------------------------------------------------------------------

void UITextArea::invalidatePaint()
{
    painted_.clear();
    painted_cursor_.clear();
    paint_dirty_ = true;
    markDirty();
}

void UITextArea::paint()
{
    if (!term_ || mode_ == Mode::Log) return;
    paint_dirty_ = false;
    relayout();
    const int cols = columns(), h = rows();
    if (static_cast<int>(painted_.size()) != h) {
        painted_.assign(static_cast<size_t>(h), std::string("\x01"));   // never equal to a real row
        painted_cursor_.clear();
    }
    const bool wrapping = wrap_ && mode_ == Mode::Document;
    const int hs = wrapping ? 0 : hscroll_;
    const auto [sel_a, sel_b] = editor.selection();
    const bool has_sel = editor.hasSelection();
    mcrf::TermStyle plain, selected, muted;
    selected.bg = mcrf::TermColor::palette(kSelectionSlot);
    muted.fg = mcrf::TermColor::palette(kMutedSlot);
    const bool show_placeholder = mode_ == Mode::Input && !placeholder.empty() &&
                                  editor.doc.lineCount() == 1 && editor.doc.line(0).empty();
    std::string out;
    for (int r = 0; r < h; ++r) {
        mcrf::TerminalWriter w;
        w.at(0, r);
        int x = 0;   // cell column on screen
        const int vrow = top_row_ + r;
        if (show_placeholder && vrow == 0) {
            const std::u32string ph = mcrf::widgets::decode(placeholder);
            w.style(muted);
            for (char32_t cp : ph) {
                if (cp < 0x20 || (cp >= 0x7F && cp < 0xA0)) continue;
                const int nx = advanceX(x, cp);
                if (nx > cols) break;
                if (cp == U'\t') { for (int k = x; k < nx; ++k) w.codepoint(U' '); }
                else w.codepoint(cp);
                x = nx;
            }
        } else if (vrow < static_cast<int>(rows_.size())) {
            const VRow& row = rows_[static_cast<size_t>(vrow)];
            const std::u32string& line = editor.doc.line(row.line);
            const std::vector<mcrf::text::Span>* spans =
                color_ && !syntax_.empty() ? &syntaxSpans(row.line) : nullptr;
            size_t si = 0;
            int lx = 0;   // column in the visual row, before the horizontal scroll
            int cur_style = -1;
            // Style key: (tag + 1) * 2 + selected; tag -1 is plain text.
            auto useStyle = [&](int tag, bool sel) {
                const int key = (tag + 1) * 2 + (sel ? 1 : 0);
                if (key == cur_style) return;
                mcrf::TermStyle st = sel ? selected : plain;
                if (tag >= 0) {
                    st.fg = mcrf::TermColor::palette(static_cast<uint8_t>(kSyntaxSlot + tag));
                    st.bold = mcrf::text::tagIsBold(static_cast<mcrf::text::Tag>(tag));
                }
                w.style(st);
                cur_style = key;
            };
            for (int i = row.start; i < row.end; ++i) {
                const char32_t cp = line[static_cast<size_t>(i)];
                const int nx = advanceX(lx, cp);
                const Pos p{row.line, i};
                const bool sel = has_sel && sel_a <= p && p < sel_b;
                int tag = -1;
                if (spans) {
                    while (si < spans->size() && (*spans)[si].end <= i) ++si;
                    if (si < spans->size() && (*spans)[si].start <= i) tag = static_cast<int>((*spans)[si].tag);
                }
                if (nx > hs) {
                    const int sx = lx - hs, ex = nx - hs;
                    if (ex > cols) {
                        // A glyph cut by the right edge: blanks for what fits.
                        if (sx < cols) {
                            useStyle(-1, sel);
                            for (int k = std::max(0, sx); k < cols; ++k) w.codepoint(U' ');
                            x = cols;
                        }
                        break;
                    }
                    useStyle(tag, sel);
                    if (cp == U'\t' || sx < 0) {
                        for (int k = std::max(0, sx); k < ex; ++k) w.codepoint(U' ');   // a tab, or a glyph cut on the left
                    } else {
                        w.codepoint(cp);
                    }
                    x = ex;
                }
                lx = nx;
            }
            // A selection that runs over the line's end shows one selected cell there.
            const bool last_of_line = vrow + 1 >= static_cast<int>(rows_.size()) ||
                                      rows_[static_cast<size_t>(vrow + 1)].line != row.line;
            const Pos eol{row.line, row.end};
            if (has_sel && last_of_line && row.line < sel_b.line && sel_a <= eol && x < cols && lx >= hs) {
                w.style(selected);
                w.codepoint(U' ');
                ++x;
            }
        }
        if (x < cols) {
            w.reset();
            w.eraseToEndOfLine();
        }
        std::string bytes = w.take();
        if (bytes != painted_[static_cast<size_t>(r)]) {
            out += bytes;
            painted_[static_cast<size_t>(r)] = std::move(bytes);
        }
    }
    // The caret: the terminal's cursor, shown only when focused and editable.
    std::string cursor = "\x1b[?25l";
    if (focused_ && editable && !rows_.empty()) {
        const int r = rowOf(editor.caret) - top_row_;
        const int x = xOf(editor.caret) - hs;
        if (r >= 0 && r < h && x >= 0 && x < cols)
            cursor = "\x1b[" + std::to_string(r + 1) + ";" + std::to_string(x + 1) + "H\x1b[?25h";
    }
    if (!out.empty() || cursor != painted_cursor_) {
        out += "\x1b[0m";
        out += cursor;
        painted_cursor_ = cursor;
        term_->feed(out);
        term_->pending_output.clear();
    }
}

// ---- submit and history --------------------------------------------------------------------

bool UITextArea::submit()
{
    const std::string t = text();
    bool accepted = false;
    if (on_submit && !on_submit->isNone()) {
        PyRef cb(Py_NewRef(on_submit->borrow()));   // the callback may replace itself
        PyRef arg(PyUnicode_DecodeUTF8(t.data(), static_cast<Py_ssize_t>(t.size()), "replace"));
        if (!arg) {
            mcrf::print_callback_error("TextArea on_submit");
            return false;
        }
        PyRef r(PyObject_CallOneArg(cb.get(), arg.get()));
        if (!r) {
            mcrf::print_callback_error("TextArea on_submit");
            return false;
        }
        const int truth = PyObject_IsTrue(r.get());
        if (truth < 0) {
            mcrf::print_callback_error("TextArea on_submit");
            return false;
        }
        accepted = truth == 1;
    } else if (submit_hook) {
        accepted = submit_hook(t);
    }
    if (!accepted || mode_ != Mode::Input || McRFPy_API::exitPending()) return accepted;
    if (history_limit > 0 && !t.empty() && (history.empty() || history.back() != t)) {
        history.push_back(t);
        if (history.size() > history_limit)
            history.erase(history.begin(), history.begin() + static_cast<long>(history.size() - history_limit));
    }
    history_pos_ = -1;
    history_draft_.clear();
    if (!editor.doc.text().empty()) {
        editor.setText(U"");
        changed();
    }
    return true;
}

void UITextArea::historyStep(int dir)
{
    const int n = static_cast<int>(history.size());
    if (dir < 0) {
        if (history_pos_ == -1) {
            history_draft_ = editor.doc.text();
            history_pos_ = n - 1;
        } else if (history_pos_ > 0) {
            --history_pos_;
        } else {
            return;
        }
        editor.setText(mcrf::widgets::decode(history[static_cast<size_t>(history_pos_)]));
    } else {
        if (history_pos_ + 1 < n) {
            ++history_pos_;
            editor.setText(mcrf::widgets::decode(history[static_cast<size_t>(history_pos_)]));
        } else {
            history_pos_ = -1;
            editor.setText(history_draft_);
        }
    }
    changed();
}

// ---- keys ----------------------------------------------------------------------------------

bool UITextArea::typesText(sf::Keyboard::Key key) const
{
    return (key >= sf::Keyboard::A && key <= sf::Keyboard::Num9) ||
           (key >= sf::Keyboard::LBracket && key <= sf::Keyboard::Space) ||
           (key >= sf::Keyboard::Add && key <= sf::Keyboard::Divide) ||
           (key >= sf::Keyboard::Numpad0 && key <= sf::Keyboard::Numpad9);
}

void UITextArea::moveVertical(int delta, bool extend)
{
    relayout();
    const int r = rowOf(editor.caret);
    if (pref_x_ < 0) pref_x_ = xOf(editor.caret);
    const int target = std::clamp(r + delta, 0, static_cast<int>(rows_.size()) - 1);
    Pos p;
    if (target == r && delta < 0) p = {0, 0};                 // Up on the first row: the start
    else if (target == r && delta > 0) p = editor.doc.end();  // Down on the last row: the end
    else p = posAtRow(target, pref_x_);
    const int keep = pref_x_;
    editor.setCaret(p, extend);
    pref_x_ = keep;
    ensureCaretVisible();
}

InputResult UITextArea::editKey(const mcrf::InputEvent& ev)
{
    if (ev.state == mcrf::KeyState::Released) return InputResult::Pass;
    const bool prim = mcrf::widgets::primary(ev.mods);
    const bool shift = ev.mods.shift;
    const bool doc = mode_ == Mode::Document;
    using K = sf::Keyboard;
    auto moved = [&](Pos p) {
        editor.setCaret(p, shift);
        pref_x_ = -1;
        ensureCaretVisible();
        paint_dirty_ = true;
        markDirty();
        return InputResult::Consumed;
    };
    auto edited = [&](bool changed_text) {
        if (changed_text) changed();
        return InputResult::Consumed;
    };

    if (prim && !ev.mods.alt) {
        switch (ev.key) {
            case K::A:
                editor.selectAll();
                paint_dirty_ = true;
                markDirty();
                return InputResult::Consumed;
            case K::C: return copy() ? InputResult::Consumed : InputResult::Pass;
            case K::X: return cut() ? InputResult::Consumed : InputResult::Pass;
            case K::V: if (!editable) return InputResult::Pass; paste(); return InputResult::Consumed;
            case K::Z:
                if (!editable) return InputResult::Pass;
                if (shift) redo(); else undo();
                return InputResult::Consumed;
            case K::Y:
                if (!editable) return InputResult::Pass;
                redo();
                return InputResult::Consumed;
            default: break;
        }
    }
    const Pos c = editor.caret;
    switch (ev.key) {
        case K::Left:
            if (editor.hasSelection() && !shift) return moved(editor.selection().first);
            if (prim) return moved(editor.wordLeft(c));
            if (c.col > 0) return moved({c.line, c.col - 1});
            if (c.line > 0) return moved({c.line - 1, static_cast<int>(editor.doc.line(c.line - 1).size())});
            return moved(c);
        case K::Right:
            if (editor.hasSelection() && !shift) return moved(editor.selection().second);
            if (prim) return moved(editor.wordRight(c));
            if (c.col < static_cast<int>(editor.doc.line(c.line).size())) return moved({c.line, c.col + 1});
            if (c.line + 1 < editor.doc.lineCount()) return moved({c.line + 1, 0});
            return moved(c);
        case K::Up:
        case K::Down:
            if (!doc) {
                if (history.empty() || !editable) return InputResult::Pass;
                if (ev.key == K::Down && history_pos_ == -1) return InputResult::Pass;
                historyStep(ev.key == K::Up ? -1 : 1);
                return InputResult::Consumed;
            }
            moveVertical(ev.key == K::Up ? -1 : 1, shift);
            paint_dirty_ = true;
            markDirty();
            return InputResult::Consumed;
        case K::PageUp:
        case K::PageDown:
            if (!doc) return InputResult::Pass;
            moveVertical((ev.key == K::PageUp ? -1 : 1) * std::max(1, rows() - 1), shift);
            paint_dirty_ = true;
            markDirty();
            return InputResult::Consumed;
        case K::Home: {
            if (prim) return moved({0, 0});
            const int ind = editor.indentOf(c.line);
            return moved({c.line, c.col == ind ? 0 : ind});   // smart Home: the indent, then column 0
        }
        case K::End:
            if (prim) return moved(editor.doc.end());
            return moved({c.line, static_cast<int>(editor.doc.line(c.line).size())});
        case K::Backspace:
            if (!editable) return InputResult::Pass;
            return edited(editor.deleteBackward(prim));
        case K::Delete:
            if (!editable) return InputResult::Pass;
            return edited(editor.deleteForward(prim));
        case K::Enter: {
            const bool want_submit = doc ? prim : true;
            if (want_submit) {
                if (!(on_submit && !on_submit->isNone()) && !submit_hook) return InputResult::Pass;
                submit();
                return InputResult::Consumed;
            }
            if (!editable || ev.mods.alt) return InputResult::Pass;
            // A new line keeps the current line's indentation.
            const std::u32string& line = editor.doc.line(c.line);
            std::u32string ins = U"\n" + line.substr(0, static_cast<size_t>(std::min(editor.indentOf(c.line), c.col)));
            ins += extraIndentAfter(c);
            editor.breakUndoGroup();
            const bool ch = editor.replaceSelection(ins, false);
            return edited(ch);
        }
        case K::Tab:
            if (!doc || !editable || prim || ev.mods.alt) return InputResult::Pass;
            return edited(editor.indent(shift));
        case K::Escape:
            return InputResult::Pass;   // never the widget's
        default:
            break;
    }
    // A key that types text: the Text event does the typing; the key is consumed so that an
    // ancestor's hotkey does not fire while typing.
    if (editable && !prim && !ev.mods.alt && typesText(ev.key)) return InputResult::Consumed;
    return InputResult::Pass;
}

std::u32string UITextArea::extraIndentAfter(Pos caret)
{
    if (syntax_ != "python") return U"";
    // After a line that ends (before the caret) with a ':' operator -- not one in a comment or
    // a string -- the new line is indented four more.
    const std::u32string& line = editor.doc.line(caret.line);
    int i = std::min(caret.col, static_cast<int>(line.size())) - 1;
    const auto& spans = syntaxSpans(caret.line);
    // Skip blanks and a trailing comment.
    for (const auto& s : spans)
        if (s.tag == mcrf::text::Tag::Comment && s.start <= i) i = std::min(i, s.start - 1);
    while (i >= 0 && (line[static_cast<size_t>(i)] == U' ' || line[static_cast<size_t>(i)] == U'\t')) --i;
    if (i < 0 || line[static_cast<size_t>(i)] != U':') return U"";
    for (const auto& s : spans)
        if (s.start <= i && i < s.end) return s.tag == mcrf::text::Tag::Op ? U"    " : U"";
    return U"";
}

InputResult UITextArea::editInput(const mcrf::InputEvent& ev)
{
    switch (ev.kind) {
        case InputKind::MouseButton: {
            if (ev.button != sf::Mouse::Left) return InputResult::Pass;
            if (ev.state == mcrf::KeyState::Pressed) {
                relayout();
                const Pos p = posAtCell(cellAt(ev.local));
                editor.setCaret(p, ev.mods.shift);
                pref_x_ = -1;
                mouse_selecting_ = true;
                ensureCaretVisible();
            } else {
                mouse_selecting_ = false;
            }
            paint_dirty_ = true;
            markDirty();
            return InputResult::Consumed;   // the press captures: a drag selects (#590)
        }
        case InputKind::MouseMove: {
            if (!mouse_selecting_ || !(ev.buttons_down & (1u << sf::Mouse::Left))) return InputResult::Pass;
            relayout();
            editor.setCaret(posAtCell(cellAt(ev.local)), true);
            pref_x_ = -1;
            ensureCaretVisible();   // dragging past an edge scrolls
            paint_dirty_ = true;
            markDirty();
            return InputResult::Pass;
        }
        case InputKind::Scroll: {
            if (mode_ != Mode::Document) return InputResult::Pass;
            wheel_rem_ += ev.scroll.y * 3.0;
            const int rws = static_cast<int>(wheel_rem_);
            wheel_rem_ -= static_cast<double>(rws);
            if (rws == 0) return InputResult::Pass;
            const int before = top_row_;
            setScrollRow(top_row_ - rws);
            return top_row_ == before ? InputResult::Pass : InputResult::Consumed;
        }
        case InputKind::Key:
            return editKey(ev);
        case InputKind::Text: {
            if (!editable) return InputResult::Pass;
            const char32_t cp = static_cast<char32_t>(ev.codepoint);
            const std::u32string s = mcrf::text::sanitize(std::u32string(1, cp), mode_ == Mode::Input);
            if (s.empty()) return InputResult::Pass;
            if (editor.replaceSelection(s, true)) changed();
            return InputResult::Consumed;
        }
        default:
            return InputResult::Pass;
    }
}
