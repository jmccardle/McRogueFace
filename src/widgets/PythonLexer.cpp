#include "widgets/PythonLexer.h"
#include <algorithm>
#include <array>
#include <unordered_set>

namespace mcrf {
namespace text {

const char* tagName(Tag t)
{
    static const char* names[] = {"keyword", "keyword_constant", "soft_keyword", "builtin", "definition",
                                  "string",  "number",           "comment",      "op",      "prompt"};
    const int i = static_cast<int>(t);
    return i >= 0 && i < kTagCount ? names[i] : "";
}

bool tagIsBold(Tag t)
{
    return t == Tag::Keyword || t == Tag::KeywordConstant || t == Tag::SoftKeyword || t == Tag::Definition ||
           t == Tag::Prompt;
}

namespace {

// keyword.kwlist, keyword.softkwlist and dir(builtins) without the _names, of Python 3.15
// (tests/unit/textarea_syntax_test.py holds them to the running interpreter's).
const char* const kKeywords[] = {
    "False", "None", "True", "and", "as", "assert", "async", "await", "break", "class", "continue", "def",
    "del", "elif", "else", "except", "finally", "for", "from", "global", "if", "import", "in", "is",
    "lambda", "nonlocal", "not", "or", "pass", "raise", "return", "try", "while", "with", "yield"};
const char* const kSoftKeywords[] = {"_", "case", "lazy", "match", "type"};
const char* const kBuiltins[] = {
    "ArithmeticError", "AssertionError", "AttributeError", "BaseException", "BaseExceptionGroup",
    "BlockingIOError", "BrokenPipeError", "BufferError", "BytesWarning", "ChildProcessError",
    "ConnectionAbortedError", "ConnectionError", "ConnectionRefusedError", "ConnectionResetError",
    "DeprecationWarning", "EOFError", "Ellipsis", "EncodingWarning", "EnvironmentError", "Exception",
    "ExceptionGroup", "False", "FileExistsError", "FileNotFoundError", "FloatingPointError", "FutureWarning",
    "GeneratorExit", "IOError", "ImportCycleError", "ImportError", "ImportWarning", "IndentationError",
    "IndexError", "InterruptedError", "IsADirectoryError", "KeyError", "KeyboardInterrupt", "LookupError",
    "MemoryError", "ModuleNotFoundError", "NameError", "None", "NotADirectoryError", "NotImplemented",
    "NotImplementedError", "OSError", "OverflowError", "PendingDeprecationWarning", "PermissionError",
    "ProcessLookupError", "PythonFinalizationError", "RecursionError", "ReferenceError", "ResourceWarning",
    "RuntimeError", "RuntimeWarning", "StopAsyncIteration", "StopIteration", "SyntaxError", "SyntaxWarning",
    "SystemError", "SystemExit", "TabError", "TimeoutError", "True", "TypeError", "UnboundLocalError",
    "UnicodeDecodeError", "UnicodeEncodeError", "UnicodeError", "UnicodeTranslateError", "UnicodeWarning",
    "UserWarning", "ValueError", "Warning", "ZeroDivisionError", "abs", "aiter", "all", "anext", "any",
    "ascii", "bin", "bool", "breakpoint", "bytearray", "bytes", "callable", "chr", "classmethod", "compile",
    "complex", "copyright", "credits", "delattr", "dict", "dir", "divmod", "enumerate", "eval", "exec",
    "exit", "filter", "float", "format", "frozendict", "frozenset", "getattr", "globals", "hasattr", "hash",
    "help", "hex", "id", "input", "int", "isinstance", "issubclass", "iter", "len", "license", "list",
    "locals", "map", "max", "memoryview", "min", "next", "object", "oct", "open", "ord", "pow", "print",
    "property", "quit", "range", "repr", "reversed", "round", "sentinel", "set", "setattr", "slice",
    "sorted", "staticmethod", "str", "sum", "super", "tuple", "type", "vars", "zip"};

using Set = std::unordered_set<std::u32string>;

Set makeSet(const char* const* b, const char* const* e)
{
    Set s;
    for (auto p = b; p != e; ++p) {
        std::u32string w;
        for (const char* c = *p; *c; ++c) w.push_back(static_cast<char32_t>(*c));
        s.insert(std::move(w));
    }
    return s;
}

const Set& keywords() { static const Set s = makeSet(std::begin(kKeywords), std::end(kKeywords)); return s; }
const Set& softKeywords() { static const Set s = makeSet(std::begin(kSoftKeywords), std::end(kSoftKeywords)); return s; }
const Set& builtins() { static const Set s = makeSet(std::begin(kBuiltins), std::end(kBuiltins)); return s; }

bool eq(std::u32string_view a, const char* b)
{
    size_t i = 0;
    for (; b[i]; ++i)
        if (i >= a.size() || a[i] != static_cast<char32_t>(b[i])) return false;
    return i == a.size();
}

bool isIdStart(char32_t c) { return c == U'_' || (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z') || c >= 0x80; }
bool isIdChar(char32_t c) { return isIdStart(c) || (c >= U'0' && c <= U'9'); }
bool isDigit(char32_t c) { return c >= U'0' && c <= U'9'; }

// Tokens of one line, as tokenize sees them (pass 1), then coloured (pass 2).
enum class Kind : uint8_t { None, Name, Number, String, Comment, Op };
struct Tok {
    Kind kind;
    int start, end;
};

// The kinds a continued line remembers of its last token (LexState::prev).
enum Prev : uint8_t { PrevLineStart = 0, PrevColon, PrevSemicolon, PrevDot, PrevCase, PrevOther };

const char* const kOps3[] = {"**=", "//=", ">>=", "<<=", "...", "!="};
const char* const kOps2[] = {"->", ":=", "==", "!=", "<=", ">=", "**", "//", "<<", ">>", "+=", "-=", "*=",
                             "/=", "%=", "&=", "|=", "^=", "@="};

bool isOpChar(char32_t c)
{
    switch (c) {
        case U'(': case U')': case U'[': case U']': case U'{': case U'}': case U':': case U',': case U';':
        case U'+': case U'-': case U'*': case U'/': case U'|': case U'&': case U'<': case U'>': case U'=':
        case U'.': case U'%': case U'~': case U'^': case U'@': case U'!':
            return true;
        default:
            return false;
    }
}

int opLength(std::u32string_view line, size_t i)
{
    for (const char* op : kOps3)
        if (i + 3 <= line.size() && eq(line.substr(i, 3), op)) return 3;
    for (const char* op : kOps2)
        if (i + 2 <= line.size() && eq(line.substr(i, 2), op)) return 2;
    return 1;
}

// A string prefix (r, u, b, f, t, and the two-letter mixes), lower-cased check.
bool stringPrefix(std::u32string_view name, bool& raw, bool& fmt)
{
    if (name.size() > 2 || name.empty()) return false;
    bool r = false, b = false, u = false, f = false, t = false;
    for (char32_t c : name) {
        switch (c) {
            case U'r': case U'R': if (r) return false; r = true; break;
            case U'b': case U'B': if (b) return false; b = true; break;
            case U'u': case U'U': if (u) return false; u = true; break;
            case U'f': case U'F': if (f) return false; f = true; break;
            case U't': case U'T': if (t) return false; t = true; break;
            default: return false;
        }
    }
    if (u && name.size() > 1) return false;
    if ((b ? 1 : 0) + (f ? 1 : 0) + (t ? 1 : 0) > 1) return false;
    raw = r;
    fmt = f || t;
    return true;
}

size_t scanNumber(std::u32string_view s, size_t i)
{
    const size_t n = s.size();
    auto digits = [&](size_t j, auto ok) {
        while (j < n && (ok(s[j]) || (s[j] == U'_' && j + 1 < n && ok(s[j + 1])))) ++j;
        return j;
    };
    auto dec = [](char32_t c) { return isDigit(c); };
    if (s[i] == U'0' && i + 1 < n) {
        const char32_t x = s[i + 1];
        if (x == U'x' || x == U'X')
            return digits(i + 2, [](char32_t c) { return isDigit(c) || (c >= U'a' && c <= U'f') || (c >= U'A' && c <= U'F'); });
        if (x == U'o' || x == U'O') return digits(i + 2, [](char32_t c) { return c >= U'0' && c <= U'7'; });
        if (x == U'b' || x == U'B') return digits(i + 2, [](char32_t c) { return c == U'0' || c == U'1'; });
    }
    size_t j = s[i] == U'.' ? i : digits(i, dec);
    if (j < n && s[j] == U'.') j = digits(j + 1, dec);
    if (j < n && (s[j] == U'e' || s[j] == U'E')) {
        size_t k = j + 1;
        if (k < n && (s[k] == U'+' || s[k] == U'-')) ++k;
        if (k < n && isDigit(s[k])) j = digits(k, dec);
    }
    if (j < n && (s[j] == U'j' || s[j] == U'J')) ++j;
    return j;
}

}  // namespace

bool isPythonKeyword(std::u32string_view s) { return keywords().count(std::u32string(s)) > 0; }
bool isPythonSoftKeyword(std::u32string_view s) { return softKeywords().count(std::u32string(s)) > 0; }
bool isPythonBuiltin(std::u32string_view s) { return builtins().count(std::u32string(s)) > 0; }

LexState lexPythonLine(std::u32string_view line, const LexState& in, std::vector<Span>& out)
{
    LexState st = in;
    const size_t n = line.size();
    std::vector<Tok> toks;
    auto emit = [&](Kind k, size_t a, size_t b) {
        if (b > a) toks.push_back({k, static_cast<int>(a), static_cast<int>(b)});
    };
    bool continued = false;
    size_t i = 0;
    size_t str_start = 0;   // where the innermost open string's current token began on this line

    // ---- pass 1: tokens ----
    while (i < n) {
        if (!st.stack.empty() && st.stack.back().kind == 0) {
            // Inside a string (or an f-string's literal part).
            LexState::Ctx& c = st.stack.back();
            const size_t q = c.triple ? 3 : 1;
            bool closed = false;
            size_t j = i;
            while (j < n) {
                const char32_t ch = line[j];
                if (ch == U'\\') {
                    if (j + 1 >= n) { j = n; break; }   // a continuation: the string goes on
                    j += 2;
                    continue;
                }
                if (c.fmt && (ch == U'{' || ch == U'}')) {
                    if (j + 1 < n && line[j + 1] == ch) { j += 2; continue; }   // {{ and }} are literal
                    if (ch == U'{') break;
                    ++j;   // a lone } (invalid): literal
                    continue;
                }
                if (ch == c.quote) {
                    if (q == 1 || (j + 2 < n && line[j + 1] == c.quote && line[j + 2] == c.quote)) {
                        closed = true;
                        break;
                    }
                }
                ++j;
            }
            if (closed) {
                const size_t end = j + q;
                emit(Kind::String, std::min(str_start, j), end);
                st.stack.pop_back();
                i = end;
                continue;
            }
            if (j < n && c.fmt && line[j] == U'{') {
                emit(Kind::String, str_start, j);
                emit(Kind::Op, j, j + 1);
                LexState::Ctx f;
                f.kind = 1;
                st.stack.push_back(f);
                i = j + 1;
                continue;
            }
            // The line ended inside the string.
            emit(Kind::String, str_start, n);
            const bool backslash = n > 0 && line[n - 1] == U'\\';
            if (!c.triple && !backslash) st.stack.pop_back();   // unterminated: it ends here
            i = n;
            break;
        }
        if (!st.stack.empty() && st.stack.back().kind == 2) {
            // A replacement field's format spec: literal, with nested fields.
            size_t j = i;
            while (j < n && line[j] != U'{' && line[j] != U'}') ++j;
            emit(Kind::String, i, j);
            if (j >= n) { i = n; break; }
            emit(Kind::Op, j, j + 1);
            if (line[j] == U'{') {
                LexState::Ctx f;
                f.kind = 1;
                st.stack.push_back(f);
            } else {
                st.stack.pop_back();   // the spec
                if (!st.stack.empty() && st.stack.back().kind == 1) st.stack.pop_back();   // its field
                str_start = j + 1;
            }
            i = j + 1;
            continue;
        }
        // Code (the top level, or inside a replacement field).
        LexState::Ctx* field = !st.stack.empty() && st.stack.back().kind == 1 ? &st.stack.back() : nullptr;
        const char32_t ch = line[i];
        if (ch == U' ' || ch == U'\t' || ch == U'\f') { ++i; continue; }
        if (ch == U'#') { emit(Kind::Comment, i, n); i = n; break; }
        if (ch == U'\\' && i + 1 == n) { continued = true; i = n; break; }
        if (isIdStart(ch)) {
            size_t j = i + 1;
            while (j < n && isIdChar(line[j])) ++j;
            bool raw = false, fmt = false;
            if (j < n && (line[j] == U'\'' || line[j] == U'"') && stringPrefix(line.substr(i, j - i), raw, fmt)) {
                LexState::Ctx s;
                s.kind = 0;
                s.quote = line[j];
                s.raw = raw;
                s.fmt = fmt;
                s.triple = j + 2 < n && line[j + 1] == s.quote && line[j + 2] == s.quote;
                const size_t body = j + (s.triple ? 3 : 1);
                if (fmt) emit(Kind::String, i, body);   // FSTRING_START
                str_start = fmt ? body : i;
                st.stack.push_back(s);
                i = body;
                continue;
            }
            emit(Kind::Name, i, j);
            i = j;
            continue;
        }
        if (isDigit(ch) || (ch == U'.' && i + 1 < n && isDigit(line[i + 1]))) {
            const size_t j = scanNumber(line, i);
            emit(Kind::Number, i, j);
            i = j;
            continue;
        }
        if (ch == U'\'' || ch == U'"') {
            LexState::Ctx s;
            s.kind = 0;
            s.quote = ch;
            s.triple = i + 2 < n && line[i + 1] == ch && line[i + 2] == ch;
            str_start = i;
            st.stack.push_back(s);
            i += s.triple ? 3 : 1;
            continue;
        }
        if (field && field->depth == 0) {
            if (ch == U'}') {
                emit(Kind::Op, i, i + 1);
                st.stack.pop_back();
                str_start = i + 1;
                ++i;
                continue;
            }
            if (ch == U':') {
                emit(Kind::Op, i, i + 1);
                LexState::Ctx spec;
                spec.kind = 2;
                st.stack.push_back(spec);
                ++i;
                continue;
            }
            if (ch == U'!' && !(i + 1 < n && line[i + 1] == U'=')) {
                emit(Kind::Op, i, i + 1);
                ++i;
                continue;
            }
        }
        if (isOpChar(ch)) {
            const int len = opLength(line, i);
            if (field && len == 1) {
                if (ch == U'(' || ch == U'[' || ch == U'{') ++field->depth;
                else if (ch == U')' || ch == U']' || ch == U'}') --field->depth;
            }
            emit(Kind::Op, i, i + len);
            i += len;
            continue;
        }
        ++i;   // anything else is not coloured
    }

    // ---- pass 2: colours, as gen_colors_from_token_stream gives them ----
    auto text = [&](const Tok& t) { return line.substr(static_cast<size_t>(t.start), static_cast<size_t>(t.end - t.start)); };
    // The previous token of the first one on this line: a line start, unless this line continues
    // the last one (then that line's last token).
    const uint8_t prev0 = in.prev;
    auto prevIsLineStart = [&](int k, bool semicolon_too) {
        if (k >= 0) {
            const Tok& p = toks[static_cast<size_t>(k)];
            return p.kind == Kind::Op && (eq(text(p), ":") || (semicolon_too && eq(text(p), ";")));
        }
        return prev0 == PrevLineStart || prev0 == PrevColon || (semicolon_too && prev0 == PrevSemicolon);
    };
    auto prevIsDot = [&](int k) {
        if (k >= 0) return toks[static_cast<size_t>(k)].kind == Kind::Op && eq(text(toks[static_cast<size_t>(k)]), ".");
        return prev0 == PrevDot;
    };
    auto prevIsCase = [&](int k) {
        if (k >= 0) return toks[static_cast<size_t>(k)].kind == Kind::Name && eq(text(toks[static_cast<size_t>(k)]), "case");
        return prev0 == PrevCase;
    };
    for (size_t k = 0; k < toks.size(); ++k) {
        const Tok& t = toks[k];
        const int pk = static_cast<int>(k) - 1;
        const Tok* next = k + 1 < toks.size() ? &toks[k + 1] : nullptr;
        auto add = [&](Tag tag) { out.push_back({t.start, t.end, tag}); };
        switch (t.kind) {
            case Kind::String: add(Tag::String); break;
            case Kind::Comment: add(Tag::Comment); break;
            case Kind::Number: add(Tag::Number); break;
            case Kind::Op: {
                const auto s = text(t);
                if (s.size() == 1 && (s[0] == U'(' || s[0] == U'[' || s[0] == U'{')) ++st.brackets;
                else if (s.size() == 1 && (s[0] == U')' || s[0] == U']' || s[0] == U'}')) --st.brackets;
                add(Tag::Op);
                break;
            }
            case Kind::Name: {
                const auto s = text(t);
                if (st.def_pending) {
                    st.def_pending = false;
                    add(Tag::Definition);
                    break;
                }
                if (isPythonKeyword(s)) {
                    add(eq(s, "True") || eq(s, "False") || eq(s, "None") ? Tag::KeywordConstant : Tag::Keyword);
                    if (eq(s, "def") || eq(s, "class")) st.def_pending = true;
                    break;
                }
                if (isPythonSoftKeyword(s) && st.brackets == 0) {
                    bool used = false;
                    const bool nextNum = next && (next->kind == Kind::Number || next->kind == Kind::String);
                    const auto ns = next ? text(*next) : std::u32string_view();
                    const bool nextOp = next && next->kind == Kind::Op;
                    const bool nextName = next && next->kind == Kind::Name;
                    if (eq(s, "match") && prevIsLineStart(pk, false)) {
                        if (nextNum) used = true;
                        else if (nextOp) used = eq(ns, "(") || eq(ns, "*") || eq(ns, "-") || eq(ns, "+") || eq(ns, "[") ||
                                                eq(ns, "{") || eq(ns, "~") || eq(ns, "...");
                        else if (nextName)
                            used = isPythonKeyword(ns) ? (eq(ns, "False") || eq(ns, "None") || eq(ns, "True") ||
                                                          eq(ns, "await") || eq(ns, "lambda") || eq(ns, "not"))
                                                       : true;
                    } else if (eq(s, "case") && prevIsLineStart(pk, false)) {
                        if (nextNum) used = true;
                        else if (nextOp) used = eq(ns, "(") || eq(ns, "*") || eq(ns, "-") || eq(ns, "[") || eq(ns, "{");
                        else if (nextName)
                            used = isPythonKeyword(ns) ? (eq(ns, "False") || eq(ns, "None") || eq(ns, "True")) : true;
                    } else if (eq(s, "_") && prevIsCase(pk) && nextOp && eq(ns, ":")) {
                        used = true;
                    } else if (eq(s, "type") && prevIsLineStart(pk, false) && nextName) {
                        used = !isPythonKeyword(ns);
                    } else if (eq(s, "lazy") && prevIsLineStart(pk, true) && nextName) {
                        used = eq(ns, "import") || eq(ns, "from");
                    }
                    if (used) {
                        add(Tag::SoftKeyword);
                        break;
                    }
                }
                if (isPythonBuiltin(s) && !prevIsDot(pk)) add(Tag::Builtin);
                break;
            }
            default: break;
        }
    }

    // ---- the state at the end of the line ----
    st.prev = PrevLineStart;
    if (continued && !toks.empty()) {
        const Tok& last = toks.back();
        const auto s = text(last);
        if (last.kind == Kind::Op && eq(s, ":")) st.prev = PrevColon;
        else if (last.kind == Kind::Op && eq(s, ";")) st.prev = PrevSemicolon;
        else if (last.kind == Kind::Op && eq(s, ".")) st.prev = PrevDot;
        else if (last.kind == Kind::Name && eq(s, "case")) st.prev = PrevCase;
        else st.prev = PrevOther;
    } else if (continued) {
        st.prev = in.prev;
    } else if (!st.stack.empty()) {
        // Inside a string or a field the next line does not start a logical line.
        st.prev = PrevOther;
    }
    return st;
}

}  // namespace text
}  // namespace mcrf
