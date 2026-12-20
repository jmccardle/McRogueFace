#pragma once
// The engine's shader dialect (#731, plan section 5): what a user's fragment source is written
// in, on every device that has shaders. docs/shaders.md is the user page.
//
//     uniform float time;                       // the user's own uniforms, and the engine's
//     void main() {
//         mcrf_out = texture(mcrf_texture, mcrf_uv) * mcrf_color;
//     }
//
// The device puts a prologue in front that declares mcrf_texture (the texture being drawn),
// mcrf_uv (where to sample it, 0..1, y = 1 at the top of the drawable, like gl_FragCoord),
// mcrf_color (the drawable's colour, premultiplied opacity, #563) and mcrf_out (the result),
// then a #line directive so that the driver's error lines are the user's. Names starting
// mcrf_ are reserved. The language is the common subset of GLSL 3.30 and GLSL ES 3.00.
//
// The old desktop convention (glsl120-sfml: gl_FragColor, gl_TexCoord, gl_Color, texture2D,
// `uniform sampler2D texture`, a #version line) is refused before compiling, by
// oldShaderConstruct(), with the replacement named: an error, never a translation.

#include <optional>
#include <string>
#include <string_view>

namespace mcrf::render {

// Caps::shader_dialect of every device that compiles shaders.
inline constexpr const char* kShaderDialect = "mcrf-glsl-1";

namespace detail {

// src with its comments replaced by spaces (newlines kept, so line numbers hold).
inline std::string blankComments(std::string_view src) {
    std::string out(src);
    for (std::size_t i = 0; i + 1 < out.size(); ++i) {
        if (out[i] == '/' && out[i + 1] == '/') {
            while (i < out.size() && out[i] != '\n') out[i++] = ' ';
        } else if (out[i] == '/' && out[i + 1] == '*') {
            out[i] = out[i + 1] = ' ';
            i += 2;
            while (i < out.size() && !(out[i] == '*' && i + 1 < out.size() && out[i + 1] == '/')) {
                if (out[i] != '\n') out[i] = ' ';
                ++i;
            }
            if (i < out.size()) out[i] = ' ';
            if (i + 1 < out.size()) out[i + 1] = ' ';
            ++i;
        }
    }
    return out;
}

inline bool identChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

// Position of the first whole-word occurrence of word in s at or after from, or npos.
inline std::size_t findWord(const std::string& s, std::string_view word, std::size_t from = 0) {
    for (std::size_t p = s.find(word, from); p != std::string::npos; p = s.find(word, p + 1)) {
        const bool left = p == 0 || !identChar(s[p - 1]);
        const bool right = p + word.size() >= s.size() || !identChar(s[p + word.size()]);
        if (left && right) return p;
    }
    return std::string::npos;
}

} // namespace detail

// If src uses a construct of the old dialect (outside comments), a message naming the first
// one (by position), its line, and what to write instead; otherwise nullopt.
inline std::optional<std::string> oldShaderConstruct(std::string_view src) {
    const std::string s = detail::blankComments(src);
    struct Old { const char* found; const char* instead; std::size_t pos; };
    Old olds[] = {
        {"gl_FragColor", "assign the result to mcrf_out", std::string::npos},
        {"gl_TexCoord", "use mcrf_uv (gl_TexCoord[0].xy is mcrf_uv)", std::string::npos},
        {"gl_Color", "use mcrf_color", std::string::npos},
        {"texture2D", "use texture(mcrf_texture, mcrf_uv)", std::string::npos},
        {"uniform sampler2D texture", "remove it: the prologue declares the texture as mcrf_texture",
         std::string::npos},
        {"#version", "remove it: the engine chooses the version", std::string::npos},
    };
    olds[0].pos = detail::findWord(s, "gl_FragColor");
    olds[1].pos = detail::findWord(s, "gl_TexCoord");
    olds[2].pos = detail::findWord(s, "gl_Color");
    olds[3].pos = detail::findWord(s, "texture2D");
    // `sampler2D texture` (any whitespace): a sampler named texture would also hide texture().
    for (std::size_t p = detail::findWord(s, "sampler2D"); p != std::string::npos;
         p = detail::findWord(s, "sampler2D", p + 1)) {
        std::size_t q = p + 9;
        while (q < s.size() && (s[q] == ' ' || s[q] == '\t' || s[q] == '\n' || s[q] == '\r')) ++q;
        if (q > p + 9 && s.compare(q, 7, "texture") == 0 &&
            (q + 7 >= s.size() || !detail::identChar(s[q + 7]))) {
            olds[4].pos = p;
            break;
        }
    }
    for (std::size_t p = s.find('#'); p != std::string::npos; p = s.find('#', p + 1)) {
        std::size_t q = p + 1;
        while (q < s.size() && (s[q] == ' ' || s[q] == '\t')) ++q;
        if (s.compare(q, 7, "version") == 0 && (q + 7 >= s.size() || !detail::identChar(s[q + 7]))) {
            olds[5].pos = p;
            break;
        }
    }
    const Old* first = nullptr;
    for (const Old& o : olds)
        if (o.pos != std::string::npos && (!first || o.pos < first->pos)) first = &o;
    if (!first) return std::nullopt;
    std::size_t line = 1;
    for (std::size_t i = 0; i < first->pos; ++i) line += s[i] == '\n';
    return std::string("'") + first->found + "' (line " + std::to_string(line) +
           ") is from the old shader dialect; " + first->instead +
           ". See docs/shaders.md for the migration table.";
}

} // namespace mcrf::render
