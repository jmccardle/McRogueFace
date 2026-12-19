#pragma once
// #730 (audit A3): font atlases built from C++, with no Python object and no Python error.
// Texture.from_font (PyTextureFont.cpp) and TerminalLayer's default atlas are built on this;
// so are the native widgets' atlases.
//
// Errors are C++ exceptions, in the TerminalLayer convention: std::invalid_argument is what
// from_font raises as ValueError, any other std::runtime_error (mcrf::NoDisplayError
// included) is its RuntimeError.
#include <cstdint>
#include <memory>
#include <set>

class PyFont;
class PyTexture;

namespace mcrf {

struct FontAtlasRequest {
    std::shared_ptr<PyFont> regular;       // required
    std::shared_ptr<PyFont> bold, italic;  // optional faces
    unsigned size = 16;                    // pixel size, 1..2048
    std::set<uint32_t> codepoints;         // empty: fromFontDefaultCodepoints()
    int cell_w = 0, cell_h = 0;            // 0: derived from the font (from_font's cell=)
};

// Texture.from_font's default codepoints: printable ASCII and Box Drawing (U+2500-U+257F).
std::set<uint32_t> fromFontDefaultCodepoints();

// The native widgets' codepoints (plan-730 §3.4): the from_font defaults plus Latin-1
// Supplement, Latin Extended-A, General Punctuation, Arrows, Mathematical Operators, Misc
// Technical, Block Elements, Geometric Shapes, Misc Symbols and Dingbats.
std::set<uint32_t> widgetCodepoints();

// Rasterises the atlas (the whole of Texture.from_font after argument parsing). Needs a
// display (#451); throws as described above. Never returns nullptr.
std::shared_ptr<PyTexture> buildFontAtlas(const FontAtlasRequest& request);

enum class AtlasCharset { FromFontDefault, Widget };

// An atlas of `font` at `size` px with a charset, shared by every user while one is alive:
// the cache holds atlases weakly, keyed by (font, size, charset), so nothing outlives its
// users and a new font object gets a new atlas. Throws as buildFontAtlas does.
std::shared_ptr<PyTexture> sharedFontAtlas(const std::shared_ptr<PyFont>& font, unsigned size,
                                           AtlasCharset charset);

}  // namespace mcrf
