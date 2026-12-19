#include "widgets/TextDocument.h"
#include <algorithm>

namespace mcrf {
namespace text {

Pos advancePos(Pos at, std::u32string_view s)
{
    for (char32_t c : s) {
        if (c == U'\n') { ++at.line; at.col = 0; }
        else ++at.col;
    }
    return at;
}

static bool forbidden(char32_t c)
{
    if (c == U'\t' || c == U'\n' || c == U'\r') return false;
    return c < 0x20 || (c >= 0x7F && c < 0xA0);
}

bool hasForbiddenControl(std::u32string_view s)
{
    return std::any_of(s.begin(), s.end(), forbidden);
}

std::u32string sanitize(std::u32string_view s, bool single_line)
{
    std::u32string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        char32_t c = s[i];
        if (c == U'\r') {
            if (i + 1 < s.size() && s[i + 1] == U'\n') ++i;
            c = U'\n';
        }
        if (forbidden(c)) continue;
        if (c == U'\n' && single_line) c = U' ';
        out.push_back(c);
    }
    return out;
}

// ---- Document ------------------------------------------------------------------------------

std::u32string Document::text() const
{
    std::u32string out;
    out.reserve(length());
    for (size_t i = 0; i < lines_.size(); ++i) {
        if (i) out.push_back(U'\n');
        out += lines_[i];
    }
    return out;
}

size_t Document::length() const
{
    size_t n = lines_.size() - 1;
    for (const auto& l : lines_) n += l.size();
    return n;
}

void Document::setText(std::u32string_view t)
{
    const int old_count = lineCount();
    lines_.assign(1, std::u32string());
    for (char32_t c : t) {
        if (c == U'\n') lines_.emplace_back();
        else lines_.back().push_back(c);
    }
    touched(0, old_count, lineCount());
}

Pos Document::clamp(Pos p) const
{
    p.line = std::clamp(p.line, 0, lineCount() - 1);
    p.col = std::clamp(p.col, 0, static_cast<int>(line(p.line).size()));
    return p;
}

Pos Document::insert(Pos at, std::u32string_view s)
{
    at = clamp(at);
    if (s.empty()) return at;
    std::u32string& first = lines_[static_cast<size_t>(at.line)];
    const std::u32string tail = first.substr(static_cast<size_t>(at.col));
    first.erase(static_cast<size_t>(at.col));
    std::vector<std::u32string> added;
    std::u32string cur;
    bool split = false;
    for (char32_t c : s) {
        if (c == U'\n') {
            if (!split) first += cur;
            else added.push_back(cur);
            cur.clear();
            split = true;
        } else {
            cur.push_back(c);
        }
    }
    Pos end;
    if (!split) {
        first += cur;
        end = {at.line, static_cast<int>(first.size())};
        first += tail;
    } else {
        end = {at.line + static_cast<int>(added.size()) + 1, static_cast<int>(cur.size())};
        added.push_back(cur + tail);
        lines_.insert(lines_.begin() + at.line + 1, added.begin(), added.end());
    }
    touched(at.line, 1, split ? static_cast<int>(added.size()) + 1 : 1);
    return end;
}

std::u32string Document::slice(Pos a, Pos b) const
{
    a = clamp(a);
    b = clamp(b);
    if (b < a) std::swap(a, b);
    if (a.line == b.line)
        return line(a.line).substr(static_cast<size_t>(a.col), static_cast<size_t>(b.col - a.col));
    std::u32string out = line(a.line).substr(static_cast<size_t>(a.col));
    for (int l = a.line + 1; l < b.line; ++l) {
        out.push_back(U'\n');
        out += line(l);
    }
    out.push_back(U'\n');
    out += line(b.line).substr(0, static_cast<size_t>(b.col));
    return out;
}

std::u32string Document::erase(Pos a, Pos b)
{
    a = clamp(a);
    b = clamp(b);
    if (b < a) std::swap(a, b);
    if (a == b) return {};
    std::u32string removed = slice(a, b);
    std::u32string& first = lines_[static_cast<size_t>(a.line)];
    const std::u32string tail = line(b.line).substr(static_cast<size_t>(b.col));
    first.erase(static_cast<size_t>(a.col));
    first += tail;
    if (b.line > a.line) lines_.erase(lines_.begin() + a.line + 1, lines_.begin() + b.line + 1);
    touched(a.line, b.line - a.line + 1, 1);
    return removed;
}

size_t Document::offsetOf(Pos p) const
{
    p = clamp(p);
    size_t n = 0;
    for (int l = 0; l < p.line; ++l) n += line(l).size() + 1;
    return n + static_cast<size_t>(p.col);
}

Pos Document::posOf(size_t offset) const
{
    for (int l = 0; l < lineCount(); ++l) {
        const size_t len = line(l).size();
        if (offset <= len) return {l, static_cast<int>(offset)};
        offset -= len + 1;
    }
    return end();
}

// ---- Editor --------------------------------------------------------------------------------

std::u32string Editor::selectedText() const
{
    const auto [a, b] = selection();
    return doc.slice(a, b);
}

void Editor::setCaret(Pos p, bool extend)
{
    caret = doc.clamp(p);
    if (!extend) anchor = caret;
    coalesce_ = false;
}

void Editor::select(Pos a, Pos b)
{
    anchor = doc.clamp(a);
    caret = doc.clamp(b);
    coalesce_ = false;
}

void Editor::selectAll()
{
    select({0, 0}, doc.end());
}

bool Editor::apply(Pos a, Pos b, std::u32string_view ins, bool typing)
{
    if (b < a) std::swap(a, b);
    if (a == b && ins.empty()) return false;
    Edit e;
    e.at = a;
    e.caret_before = caret;
    e.anchor_before = anchor;
    e.removed = doc.erase(a, b);
    e.inserted.assign(ins.begin(), ins.end());
    const Pos end = doc.insert(a, ins);
    caret = anchor = end;
    e.caret_after = end;
    e.typing = typing;
    redo_.clear();
    // Typing coalesces into one undo step while it continues where the last typing ended.
    if (typing && coalesce_ && !undo_.empty() && undo_.back().typing && e.removed.empty() &&
        advancePos(undo_.back().at, undo_.back().inserted) == a) {
        undo_.back().inserted += e.inserted;
        undo_.back().caret_after = end;
    } else {
        undo_.push_back(std::move(e));
        if (undo_.size() > kUndoLimit) undo_.erase(undo_.begin());
    }
    coalesce_ = typing;
    return true;
}

bool Editor::replaceSelection(std::u32string_view s, bool typing)
{
    const auto [a, b] = selection();
    // A typed space ends the word being typed: the next word is its own undo step.
    const bool changed = apply(a, b, s, typing);
    if (typing && s == U" ") coalesce_ = false;
    return changed;
}

bool Editor::deleteBackward(bool word)
{
    if (hasSelection()) {
        const auto [a, b] = selection();
        return apply(a, b, U"", false);
    }
    Pos from = caret;
    if (word) from = wordLeft(caret);
    else if (caret.col > 0) from = {caret.line, caret.col - 1};
    else if (caret.line > 0) from = {caret.line - 1, static_cast<int>(doc.line(caret.line - 1).size())};
    return apply(from, caret, U"", false);
}

bool Editor::deleteForward(bool word)
{
    if (hasSelection()) {
        const auto [a, b] = selection();
        return apply(a, b, U"", false);
    }
    Pos to = caret;
    if (word) to = wordRight(caret);
    else if (caret.col < static_cast<int>(doc.line(caret.line).size())) to = {caret.line, caret.col + 1};
    else if (caret.line + 1 < doc.lineCount()) to = {caret.line + 1, 0};
    return apply(caret, to, U"", false);
}

int Editor::indentOf(int line) const
{
    const auto& l = doc.line(line);
    int i = 0;
    while (i < static_cast<int>(l.size()) && (l[static_cast<size_t>(i)] == U' ' || l[static_cast<size_t>(i)] == U'\t')) ++i;
    return i;
}

bool Editor::indent(bool dedent)
{
    const auto [a, b] = selection();
    const bool block = hasSelection() && a.line != b.line;
    if (!block && !dedent) {
        const int spaces = 4 - caret.col % 4;
        return replaceSelection(std::u32string(static_cast<size_t>(spaces), U' '), false);
    }
    // Each line of the block (a selection ending at column 0 leaves that line out), or the
    // caret's line: one undo step per line edit would be noisy, so the whole block is replaced.
    const int last = block && b.col == 0 ? b.line - 1 : b.line;
    const Pos from{a.line, 0};
    const Pos to{last, static_cast<int>(doc.line(last).size())};
    std::u32string out;
    int first_delta = 0, last_delta = 0;
    for (int l = a.line; l <= last; ++l) {
        std::u32string line = doc.line(l);
        int delta = 0;
        if (dedent) {
            int n = 0;
            while (n < 4 && n < static_cast<int>(line.size()) && line[static_cast<size_t>(n)] == U' ') ++n;
            line.erase(0, static_cast<size_t>(n));
            delta = -n;
        } else {
            line.insert(0, U"    ");
            delta = 4;
        }
        if (l == a.line) first_delta = delta;
        if (l == last) last_delta = delta;
        if (l > a.line) out.push_back(U'\n');
        out += line;
    }
    if (out == doc.slice(from, to)) return false;
    const Pos old_anchor = anchor, old_caret = caret;
    apply(from, to, out, false);
    auto shift = [&](Pos p) {
        if (p.line == a.line) p.col = std::max(0, p.col + first_delta);
        else if (p.line == last) p.col = std::max(0, p.col + last_delta);
        return doc.clamp(p);
    };
    if (block) {
        anchor = shift(old_anchor);
        caret = shift(old_caret);
    } else {
        caret = anchor = shift(old_caret);
    }
    undo_.back().caret_after = caret;
    return true;
}

bool Editor::undo()
{
    if (undo_.empty()) return false;
    Edit e = std::move(undo_.back());
    undo_.pop_back();
    doc.erase(e.at, advancePos(e.at, e.inserted));
    doc.insert(e.at, e.removed);
    caret = e.caret_before;
    anchor = e.anchor_before;
    redo_.push_back(std::move(e));
    coalesce_ = false;
    return true;
}

bool Editor::redo()
{
    if (redo_.empty()) return false;
    Edit e = std::move(redo_.back());
    redo_.pop_back();
    doc.erase(e.at, advancePos(e.at, e.removed));
    doc.insert(e.at, e.inserted);
    caret = anchor = e.caret_after;
    undo_.push_back(std::move(e));
    coalesce_ = false;
    return true;
}

void Editor::setText(std::u32string_view t)
{
    doc.setText(t);
    caret = anchor = doc.end();
    clearHistory();
}

namespace {
enum class Cls { Space, Word, Punct };
Cls classOf(char32_t c)
{
    if (c == U' ' || c == U'\t') return Cls::Space;
    if (c == U'_' || (c >= U'0' && c <= U'9') || (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z') || c >= 0x80)
        return Cls::Word;
    return Cls::Punct;
}
}  // namespace

Pos Editor::wordLeft(Pos p) const
{
    p = doc.clamp(p);
    if (p.col == 0) return p.line > 0 ? Pos{p.line - 1, static_cast<int>(doc.line(p.line - 1).size())} : p;
    const auto& l = doc.line(p.line);
    int i = p.col;
    while (i > 0 && classOf(l[static_cast<size_t>(i - 1)]) == Cls::Space) --i;
    if (i > 0) {
        const Cls c = classOf(l[static_cast<size_t>(i - 1)]);
        while (i > 0 && classOf(l[static_cast<size_t>(i - 1)]) == c) --i;
    }
    return {p.line, i};
}

Pos Editor::wordRight(Pos p) const
{
    p = doc.clamp(p);
    const auto& l = doc.line(p.line);
    const int n = static_cast<int>(l.size());
    if (p.col >= n) return p.line + 1 < doc.lineCount() ? Pos{p.line + 1, 0} : p;
    int i = p.col;
    while (i < n && classOf(l[static_cast<size_t>(i)]) == Cls::Space) ++i;
    if (i < n) {
        const Cls c = classOf(l[static_cast<size_t>(i)]);
        while (i < n && classOf(l[static_cast<size_t>(i)]) == c) ++i;
    }
    return {p.line, i};
}

}  // namespace text
}  // namespace mcrf
