#pragma once
// Checked conversions for the file importers (Tiled .tmx/.tmj/.tsx/.tsj, LDtk .ldtk).
//
// Import files are untrusted input (#721, #723). Every number an importer takes from one
// goes through these: a value that is not a number, does not fit the target type, or (for
// text) has trailing junk is an error naming the field, never a wrapped, truncated or
// default value. Errors are std::runtime_error; the loaders prefix the file path.
#include <nlohmann/json.hpp>
#include <charconv>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>

// First line of every method and getter of an import type whose `data` is set by __init__
// (TileMapFile, TileSetFile, LdtkProject). `Type.__new__(Type)` makes an object whose
// __init__ never ran; using it is a RuntimeError, not a null dereference. (WangSet and
// AutoRuleSet cannot be constructed from Python: they have no tp_new.)
#define MCRF_REQUIRE_INITIALIZED(self, type_name)                                        \
    do {                                                                                  \
        if (!(self)->data) {                                                              \
            PyErr_SetString(PyExc_RuntimeError,                                           \
                type_name " is not initialized (its __init__ never ran)");                \
            return NULL;                                                                  \
        }                                                                                 \
    } while (0)

namespace mcrf {
namespace import {

// Deepest array/object nesting accepted in a JSON import file, and deepest element nesting
// in an XML one. Real Tiled and LDtk files stay below 20. Without a limit a file of nested
// brackets overflows the stack: nlohmann::json's copy, jsonToPython() and RapidXML's
// parser all recurse once per level.
constexpr int MAX_NESTING_DEPTH = 128;

[[noreturn]] inline void fail(const std::string& what, const std::string& problem) {
    throw std::runtime_error(what + " " + problem);
}

// JSON number -> int. An integer must fit; a float must be finite and inside int's range
// (it is truncated toward zero, as before: some exporters write 16.0 for 16).
inline int jsonToInt(const nlohmann::json& v, const std::string& what) {
    constexpr long long lo = std::numeric_limits<int>::min();
    constexpr long long hi = std::numeric_limits<int>::max();
    if (v.is_number_unsigned()) {
        auto u = v.get<std::uint64_t>();
        if (u > static_cast<std::uint64_t>(hi)) fail(what, "is out of range: " + v.dump());
        return static_cast<int>(u);
    }
    if (v.is_number_integer()) {
        auto i = v.get<std::int64_t>();
        if (i < lo || i > hi) fail(what, "is out of range: " + v.dump());
        return static_cast<int>(i);
    }
    if (v.is_number_float()) {
        double d = v.get<double>();
        // Written so that NaN fails the test.
        if (!(d >= static_cast<double>(lo) && d <= static_cast<double>(hi)))
            fail(what, "is out of range: " + v.dump());
        return static_cast<int>(d);
    }
    fail(what, "must be a number, not " + std::string(v.type_name()));
}

// JSON number -> uint32 (a Tiled global tile id, flip bits included). Integers only.
inline std::uint32_t jsonToU32(const nlohmann::json& v, const std::string& what) {
    if (v.is_number_unsigned()) {
        auto u = v.get<std::uint64_t>();
        if (u > std::numeric_limits<std::uint32_t>::max()) fail(what, "is out of range: " + v.dump());
        return static_cast<std::uint32_t>(u);
    }
    if (v.is_number_integer()) fail(what, "is negative: " + v.dump());
    fail(what, "must be a non-negative integer, not " + v.dump());
}

// JSON number -> float. Must be finite and representable.
inline float jsonToFloat(const nlohmann::json& v, const std::string& what) {
    if (!v.is_number()) fail(what, "must be a number, not " + std::string(v.type_name()));
    double d = v.get<double>();
    constexpr double hi = std::numeric_limits<float>::max();
    if (!(d >= -hi && d <= hi)) fail(what, "is out of range: " + v.dump());
    return static_cast<float>(d);
}

inline float jsonFloat(const nlohmann::json& obj, const char* key, float def = 0.0f) {
    if (!obj.is_object()) return def;
    auto it = obj.find(key);
    if (it == obj.end() || it->is_null()) return def;
    return jsonToFloat(*it, std::string("'") + key + "'");
}

// obj[key] as an int; `def` when the key is absent or null (obj not an object: absent).
inline int jsonInt(const nlohmann::json& obj, const char* key, int def = 0) {
    if (!obj.is_object()) return def;
    auto it = obj.find(key);
    if (it == obj.end() || it->is_null()) return def;
    return jsonToInt(*it, std::string("'") + key + "'");
}

inline std::string trimmed(const std::string& s) {
    auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    auto e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

// Decimal text -> integer of type T. The whole (trimmed) text must be the number.
template <typename T>
inline T parseNumber(const std::string& text, const std::string& what) {
    std::string t = trimmed(text);
    // from_chars does not take a leading '+'; Tiled never writes one.
    T value{};
    auto res = std::from_chars(t.data(), t.data() + t.size(), value, 10);
    if (t.empty() || res.ec == std::errc::invalid_argument || res.ptr != t.data() + t.size())
        fail(what, "is not an integer: '" + text.substr(0, 40) + "'");
    if (res.ec == std::errc::result_out_of_range)
        fail(what, "is out of range: '" + text.substr(0, 40) + "'");
    return value;
}

// width * height of a cell grid as a count, for comparing with the number of cells a file
// supplies. Negative dimensions are an error.
inline std::uint64_t cellCount(int width, int height, const std::string& what) {
    if (width < 0 || height < 0)
        fail(what, "has a negative size: " + std::to_string(width) + "x" + std::to_string(height));
    return static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height);
}

// nlohmann::json::parse with the nesting limit. Throws nlohmann's parse_error for
// malformed JSON and std::runtime_error past the limit.
inline nlohmann::json parseJson(const std::string& text) {
    nlohmann::json::parser_callback_t limit =
        [](int depth, nlohmann::json::parse_event_t, nlohmann::json&) -> bool {
            if (depth > MAX_NESTING_DEPTH)
                throw std::runtime_error("JSON is nested more than " +
                    std::to_string(MAX_NESTING_DEPTH) + " levels deep");
            return true;
        };
    return nlohmann::json::parse(text, limit);
}

// Element nesting depth of an XML text, checked BEFORE RapidXML (a recursive-descent
// parser) sees it. Comments, CDATA, processing instructions and declarations do not nest and
// are skipped with RapidXML's own terminators ("-->", "]]>", "?>", ">");
// quoted attribute values may contain '<' and '>'. Malformed XML is left for RapidXML to
// report: this only has to be right for text RapidXML would accept.
inline void checkXmlDepth(const std::string& text) {
    int depth = 0;
    const size_t n = text.size();
    size_t i = 0;
    auto skip_past = [&](const char* terminator) {
        size_t at = text.find(terminator, i);
        i = (at == std::string::npos) ? n : at + std::char_traits<char>::length(terminator);
    };
    while (i < n) {
        if (text[i] != '<') { i++; continue; }
        if (text.compare(i, 4, "<!--") == 0) { i += 4; skip_past("-->"); continue; }
        if (text.compare(i, 9, "<![CDATA[") == 0) { i += 9; skip_past("]]>"); continue; }
        if (text.compare(i, 2, "<?") == 0) { i += 2; skip_past("?>"); continue; }
        // A DOCTYPE is refused outright (Tiled never writes one). RapidXML skips its whole
        // [ ... ] internal subset, ignoring '>' inside it, and accepts one inside element
        // content, so markup placed in the subset would be counted here and never seen by
        // RapidXML (the depth check could be walked around). The match is case-insensitive:
        // anything this refuses that RapidXML would not call a DOCTYPE is not valid Tiled anyway.
        if (i + 9 <= n && text[i + 1] == '!') {
            static const char kDoctype[] = "DOCTYPE";
            bool is_doctype = true;
            for (size_t k = 0; k < 7 && is_doctype; k++)
                is_doctype = (text[i + 2 + k] | 0x20) == (kDoctype[k] | 0x20);
            if (is_doctype)
                throw std::runtime_error("XML contains a DOCTYPE, which Tiled files do not have");
        }
        if (text.compare(i, 2, "<!") == 0) { i += 2; skip_past(">"); continue; }
        bool closing = (i + 1 < n && text[i + 1] == '/');
        // Find the tag's '>' outside quotes.
        size_t j = i + 1;
        char quote = 0;
        for (; j < n; j++) {
            char c = text[j];
            if (quote) { if (c == quote) quote = 0; }
            else if (c == '"' || c == '\'') quote = c;
            else if (c == '>') break;
        }
        bool self_closing = (j < n && j > i && text[j - 1] == '/');
        if (closing) {
            if (depth > 0) depth--;
        } else if (!self_closing) {
            if (++depth > MAX_NESTING_DEPTH)
                throw std::runtime_error("XML elements are nested more than " +
                    std::to_string(MAX_NESTING_DEPTH) + " levels deep");
        }
        i = (j < n) ? j + 1 : n;
    }
}

} // namespace import
} // namespace mcrf
