// #730 (audit A7): see TerminalWriter.h.
#include "TerminalWriter.h"

namespace mcrf {

TerminalWriter& TerminalWriter::at(int x, int y) {
    out_ += "\x1b[" + std::to_string(y + 1) + ";" + std::to_string(x + 1) + "H";
    return *this;
}

void TerminalWriter::appendColourParams(std::string& out, const TermColor& c, bool fg) {
    switch (c.kind) {
        case TermColor::Kind::Default:
            return;
        case TermColor::Kind::Palette:
            out += fg ? ";38;5;" : ";48;5;";
            out += std::to_string(c.index);
            return;
        case TermColor::Kind::Rgb:
            out += fg ? ";38;2;" : ";48;2;";
            out += std::to_string(c.rgb.r) + ";" + std::to_string(c.rgb.g) + ";" + std::to_string(c.rgb.b);
            return;
    }
}

TerminalWriter& TerminalWriter::style(const TermStyle& s) {
    out_ += "\x1b[0";
    if (s.bold) out_ += ";1";
    if (s.faint) out_ += ";2";
    if (s.italic) out_ += ";3";
    if (s.underline) out_ += ";4";
    if (s.blink) out_ += ";5";
    if (s.inverse) out_ += ";7";
    if (s.strike) out_ += ";9";
    appendColourParams(out_, s.fg, true);
    appendColourParams(out_, s.bg, false);
    out_ += "m";
    return *this;
}

TerminalWriter& TerminalWriter::reset() {
    out_ += "\x1b[0m";
    return *this;
}

TerminalWriter& TerminalWriter::codepoint(uint32_t cp) {
    if (cp < 0x80) out_ += static_cast<char>(cp);
    else if (cp < 0x800) {
        out_ += static_cast<char>(0xC0 | (cp >> 6));
        out_ += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out_ += static_cast<char>(0xE0 | (cp >> 12));
        out_ += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out_ += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out_ += static_cast<char>(0xF0 | (cp >> 18));
        out_ += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out_ += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out_ += static_cast<char>(0x80 | (cp & 0x3F));
    }
    return *this;
}

TerminalWriter& TerminalWriter::text(std::u32string_view s) {
    for (char32_t cp : s) codepoint(static_cast<uint32_t>(cp));
    return *this;
}

TerminalWriter& TerminalWriter::repeat(int n) {
    if (n > 0) out_ += "\x1b[" + std::to_string(n) + "b";
    return *this;
}

TerminalWriter& TerminalWriter::eraseToEndOfLine() {
    out_ += "\x1b[K";
    return *this;
}

TerminalWriter& TerminalWriter::eraseLine() {
    out_ += "\x1b[2K";
    return *this;
}

TerminalWriter& TerminalWriter::raw(std::string_view bytes) {
    out_.append(bytes.data(), bytes.size());
    return *this;
}

}  // namespace mcrf
