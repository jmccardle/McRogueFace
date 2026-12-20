#pragma once
// #477: text crosses into SFML only as UTF-8. sf::String(std::string) widens through
// std::locale(), one code point per byte, so a std::string of text (UTF-8, as every engine
// string is: src/Utf8.h) goes into SFML through from_utf8() and comes back through to_utf8().
// Window titles and the clipboard are the only SFML text APIs left (#755 S7: drawn text is the
// engine's own, render/text/). lint_bindings.py's text-unencoded rule holds the SFML backend to
// this. The web shim stores UTF-8 bytes already.

#include <string>

#if !defined(MCRF_SDL2)
#include <SFML/System/String.hpp>
#endif

namespace mcrf {

#if !defined(MCRF_SDL2)
inline sf::String from_utf8(const std::string& s)
{
    return sf::String::fromUtf8(s.begin(), s.end());
}

inline std::string to_utf8(const sf::String& s)
{
    const auto bytes = s.toUtf8();
    return std::string(bytes.begin(), bytes.end());
}
#else
inline const std::string& from_utf8(const std::string& s) { return s; }
inline const std::string& to_utf8(const std::string& s) { return s; }
#endif

} // namespace mcrf
