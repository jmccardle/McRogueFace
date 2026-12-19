#pragma once
// #730 (plan-730 §5.2, decision D7): a line lexer for Python source, for the editor's syntax
// colours. Line-based with an end-of-line state (open strings and f-string fields, bracket
// depth, a pending def/class name, a backslash continuation), so an edit re-lexes from its line
// until a line's start state matches the one it had. No Python runs.
//
// The tags are _colorize.Syntax's and follow _pyrepl.utils.gen_colors (the test's oracle):
// keywords, True/False/None, soft keywords in the contexts gen_colors accepts, builtins (not
// after a dot), the name after def/class, strings (an f-string's literal parts; its replacement
// fields are code), numbers, comments, operators. Where the source is not valid Python the two
// may differ: an unterminated single-quoted string is a string to the end of its line here, to
// the end of the buffer there.
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mcrf {
namespace text {

// The order is the palette band of the surface terminals: tag t is palette index 16 + t.
enum class Tag : uint8_t {
    Keyword, KeywordConstant, SoftKeyword, Builtin, Definition, String, Number, Comment, Op, Prompt, Count
};
constexpr int kTagCount = static_cast<int>(Tag::Count);
const char* tagName(Tag t);   // "keyword", "keyword_constant", ...
bool tagIsBold(Tag t);         // as _colorize draws it: keyword, keyword_constant, soft_keyword, definition, prompt

struct Span {
    int start, end;   // code points [start, end) of the line (or of the text, for highlight())
    Tag tag;
};

struct LexState {
    struct Ctx {
        uint8_t kind = 0;        // 0 a string, 1 an f-string replacement field, 2 a field's format spec
        char32_t quote = 0;      // strings
        bool triple = false, raw = false, fmt = false;
        int depth = 0;           // fields: brackets open inside the field
        bool operator==(const Ctx& o) const {
            return kind == o.kind && quote == o.quote && triple == o.triple && raw == o.raw && fmt == o.fmt &&
                   depth == o.depth;
        }
    };
    std::vector<Ctx> stack;      // innermost last
    int brackets = 0;            // gen_colors' bracket_level (every ( [ { operator, fields' braces too)
    bool def_pending = false;    // the next name is a definition
    uint8_t prev = 0;            // a backslash-continued line: the kind of its last token (0: line start)
    bool operator==(const LexState& o) const {
        return stack == o.stack && brackets == o.brackets && def_pending == o.def_pending && prev == o.prev;
    }
    bool operator!=(const LexState& o) const { return !(*this == o); }
};

// Lex one line (no newline in it), starting in `in`; append its spans to `out` (in order, not
// overlapping) and return the state at its end.
LexState lexPythonLine(std::u32string_view line, const LexState& in, std::vector<Span>& out);

// The tables, for the test that holds them to keyword.kwlist / softkwlist / dir(builtins).
bool isPythonKeyword(std::u32string_view s);
bool isPythonSoftKeyword(std::u32string_view s);
bool isPythonBuiltin(std::u32string_view s);

}  // namespace text
}  // namespace mcrf
