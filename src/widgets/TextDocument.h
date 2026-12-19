#pragma once
// #730 (plan-730 §3.3): the text document behind TextInput and the document TextArea, in C++.
// The document is the source of truth; the widget paints it onto its terminal (surface mode).
//
//   Document  lines of UTF-32 text (never empty: at least one line), with a generation counter
//             and the lowest line changed (what the line lexer re-lexes from).
//   Editor    a Document plus the caret, the selection anchor and undo/redo (typing coalesced,
//             capped at 1000 steps). Positions are (line, column) in code points.
// No Python, no drawing.
#include <climits>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mcrf {
namespace text {

struct Pos {
    int line = 0;
    int col = 0;
};
inline bool operator==(Pos a, Pos b) { return a.line == b.line && a.col == b.col; }
inline bool operator!=(Pos a, Pos b) { return !(a == b); }
inline bool operator<(Pos a, Pos b) { return a.line < b.line || (a.line == b.line && a.col < b.col); }
inline bool operator<=(Pos a, Pos b) { return !(b < a); }

// Where `at` ends up after `s` is inserted there.
Pos advancePos(Pos at, std::u32string_view s);
// Whether `s` holds a control character a document cannot hold: C0 other than \t, \n and \r,
// DEL, and C1. (\r and \r\n become \n.)
bool hasForbiddenControl(std::u32string_view s);
// `s` without those characters, \r\n and lone \r turned into \n, and (single_line) every \n
// into a space.
std::u32string sanitize(std::u32string_view s, bool single_line);

class Document {
public:
    Document() : lines_(1) {}
    int lineCount() const { return static_cast<int>(lines_.size()); }
    const std::u32string& line(int i) const { return lines_[static_cast<size_t>(i)]; }
    std::u32string text() const;              // lines joined by \n
    size_t length() const;                    // code points, newlines included
    void setText(std::u32string_view t);      // \n separates lines (sanitize first)
    Pos clamp(Pos p) const;
    Pos end() const { return {lineCount() - 1, static_cast<int>(lines_.back().size())}; }
    // Insert `s` (already sanitized) at `at`; returns the end of the inserted text.
    Pos insert(Pos at, std::u32string_view s);
    // Remove [a, b) (a <= b) and return what was removed.
    std::u32string erase(Pos a, Pos b);
    std::u32string slice(Pos a, Pos b) const;
    // Linear offset (code points from the start, newlines counting one) and back.
    size_t offsetOf(Pos p) const;
    Pos posOf(size_t offset) const;

    uint64_t generation() const { return gen_; }
    // What changed, as line replacements in order: `removed` lines from `line` became `added`
    // lines. A per-line cache (the syntax highlighter's) replays them to stay aligned.
    struct LineEdit { int line, removed, added; };
    std::vector<LineEdit> takeEdits() { std::vector<LineEdit> e; e.swap(edits_); return e; }

private:
    void touched(int line, int removed, int added) {
        ++gen_;
        // A consumer that never takes them (no highlighter) must not make this grow forever:
        // past a bound, one edit replacing everything says the same.
        if (edits_.size() >= 256) edits_.assign(1, LineEdit{0, -1, 0});
        edits_.push_back({line, removed, added});
    }
    std::vector<std::u32string> lines_;
    uint64_t gen_ = 1;
    std::vector<LineEdit> edits_;
};

class Editor {
public:
    Document doc;
    bool single_line = false;
    Pos caret, anchor;   // anchor == caret: no selection

    bool hasSelection() const { return caret != anchor; }
    std::pair<Pos, Pos> selection() const { return anchor < caret ? std::make_pair(anchor, caret) : std::make_pair(caret, anchor); }
    std::u32string selectedText() const;
    void setCaret(Pos p, bool extend);        // clamped; extend keeps the anchor
    void select(Pos a, Pos b);                // anchor a, caret b (clamped)
    void selectAll();

    // Edits (text already sanitized). Each returns whether the document changed.
    bool replaceSelection(std::u32string_view s, bool typing);
    bool deleteBackward(bool word);
    bool deleteForward(bool word);
    // Tab / Shift+Tab: with a selection over several lines, indent (dedent) each by 4 spaces;
    // otherwise Tab inserts spaces to the next multiple of 4 and Shift+Tab dedents the line.
    bool indent(bool dedent);
    bool undo();
    bool redo();
    // Replace everything; the undo history is cleared, the caret goes to the end.
    void setText(std::u32string_view t);
    void clearHistory() { undo_.clear(); redo_.clear(); coalesce_ = false; }
    // The next edit starts a new undo step (the caret moved, the focus changed, ...).
    void breakUndoGroup() { coalesce_ = false; }

    Pos wordLeft(Pos p) const;
    Pos wordRight(Pos p) const;
    // First non-blank column of the line (Home's first stop).
    int indentOf(int line) const;

    static constexpr size_t kUndoLimit = 1000;

private:
    struct Edit {
        Pos at;
        std::u32string removed, inserted;
        Pos caret_before, anchor_before, caret_after;
        bool typing = false;
    };
    // Replace [a, b) with `ins` and record it.
    bool apply(Pos a, Pos b, std::u32string_view ins, bool typing);
    std::vector<Edit> undo_, redo_;
    bool coalesce_ = false;
};

}  // namespace text
}  // namespace mcrf
