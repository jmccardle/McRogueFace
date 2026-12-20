#pragma once
// #730 (audit A7): mcrf::TerminalWriter builds the terminal input that places styled text at
// absolute cells, for TerminalLayer::submit(body, placed=true). TerminalLayer's Python helpers
// (print, set, fill, fill_rect, clear_line, apply_*) build through it, and so do C++ owners
// (the native widgets' surface repaints, plan-730 §3.3), with no Python.
//
// The writer only appends bytes; it validates nothing. Callers give it text that is printable
// (no C0/C1 controls, no surrogates) and cells inside the layer, as the helpers check.
#include "Common.h"
#include <cstdint>
#include <string>
#include <string_view>

namespace mcrf {

// A cell colour: the terminal's default, a palette index (follows the palette), or 24-bit RGB
// (opaque; alpha is ignored).
struct TermColor {
    enum class Kind : uint8_t { Default, Palette, Rgb };
    Kind kind = Kind::Default;
    uint8_t index = 0;
    mcrf::Color rgb;
    static TermColor palette(uint8_t i) { TermColor c; c.kind = Kind::Palette; c.index = i; return c; }
    static TermColor fromRgb(const mcrf::Color& col) { TermColor c; c.kind = Kind::Rgb; c.rgb = col; return c; }
};

// An SGR rendition. style() always starts from a reset (SGR 0), so a style is complete.
struct TermStyle {
    TermColor fg, bg;
    bool bold = false, faint = false, italic = false, underline = false, blink = false,
         inverse = false, strike = false;
};

class TerminalWriter {
public:
    TerminalWriter& at(int x, int y);                  // CUP to cell (x, y), 0-based
    TerminalWriter& style(const TermStyle& s);         // SGR 0;...m
    TerminalWriter& reset();                           // SGR 0
    TerminalWriter& text(std::u32string_view s);       // UTF-8
    TerminalWriter& codepoint(uint32_t cp);            // UTF-8 of one code point
    TerminalWriter& repeat(int n);                     // REP: the last glyph n more times (n >= 1)
    TerminalWriter& eraseToEndOfLine();                // EL 0
    TerminalWriter& eraseLine();                       // EL 2 (the whole line)
    TerminalWriter& raw(std::string_view bytes);       // anything else, verbatim

    const std::string& str() const { return out_; }
    std::string take() { std::string s; s.swap(out_); return s; }
    bool empty() const { return out_.empty(); }
    void clear() { out_.clear(); }

    // The SGR parameter groups of a colour (";38;5;N", ";48;2;R;G;B"; "" for the default).
    static void appendColourParams(std::string& out, const TermColor& c, bool fg);

private:
    std::string out_;
};

}  // namespace mcrf
