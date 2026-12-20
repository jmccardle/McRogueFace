#pragma once
// #755 S7: the engine font (plan-755 §2.4): one FreeType face, its stroker and its glyph pages.
// Ported from SFML 2.6 sf::Font (loadFromFile, getGlyph, loadGlyph, getKerning, getLineSpacing,
// setCurrentSize); see THIRD_PARTY_LICENSES.md for the zlib notice of the code it derives from.
// It replaces sf::Font: PyFont owns one (its metrics, #478, and Texture.from_font, #547, read
// the same face), and every text the engine draws is laid out from one (TextLayout).
//
// A glyph is rasterised exactly as SFML did it (FT_LOAD_TARGET_NORMAL | FT_LOAD_FORCE_AUTOHINT,
// emboldening, FT_Stroker outlines with round caps and joins, FT_Glyph_To_Bitmap) and packed
// into its size's page exactly as SFML packed it (GlyphCache.h), so text drawn from it has
// sf::Text's pixels.
//
// CPU only: loading, rasterising, kerning and metrics need no device and no display (#451).
// Only GlyphCache::texture() (pageTexture() here) touches the device, on the device thread.
// Not locked, like sf::Font: one thread at a time.

#include "render/text/GlyphCache.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct FT_LibraryRec_;
struct FT_FaceRec_;
struct FT_StrokerRec_;

namespace mcrf::render::text {

class Font {
public:
    // Open a font file (TrueType, OpenType, ... what FreeType reads). Throws
    // std::runtime_error saying why it could not (as SFML's loadFromFile reported).
    explicit Font(const std::string& path);
    ~Font();
    Font(const Font&) = delete;
    Font& operator=(const Font&) = delete;

    const std::string& family() const { return family_; }
    const std::string& path() const { return path_; }

    // sf::Font::getGlyph: the glyph of `codepoint` at `size` px (bold: emboldened; outline:
    // the FT_Stroker outline of that thickness, px), rasterised into the page on first use.
    // A glyph FreeType cannot load is the empty glyph (no advance, no bitmap), as in SFML; it
    // is reported once on stderr.
    const Glyph& glyph(std::uint32_t codepoint, unsigned size, bool bold = false,
                       float outline_thickness = 0.f);
    // sf::Font::getKerning: the pen offset between two code points, px, the autohinter's side
    // bearing deltas included (0 when either is 0).
    float kerning(std::uint32_t first, std::uint32_t second, unsigned size, bool bold = false);
    // sf::Font::getLineSpacing: baseline to baseline, px (FreeType's size metrics height).
    float lineSpacing(unsigned size);

    // On the device thread: the texture of the page of `size` (GlyphCache::texture).
    TextureHandle pageTexture(unsigned size) { return cache_.texture(size); }
    GlyphCache& cache() { return cache_; }

    // The face, for direct FreeType use (font metrics #478, Texture.from_font #547). Users set
    // the pixel size themselves (FT_Set_Pixel_Sizes): the face's current size is not stable.
    FT_FaceRec_* face() const { return face_; }

private:
    // sf::Font::setCurrentSize: FT_Set_Pixel_Sizes(face, 0, size) unless the face is already
    // at that size. False when FreeType refuses the size.
    bool setCurrentSize(unsigned size);
    Glyph loadGlyph(std::uint32_t codepoint, unsigned size, bool bold, float outline_thickness);

    std::string path_;
    std::string family_;
    FT_LibraryRec_* library_ = nullptr;   // one per font, as SFML did
    FT_FaceRec_* face_ = nullptr;
    FT_StrokerRec_* stroker_ = nullptr;
    GlyphCache cache_;
    std::vector<std::uint8_t> buffer_;    // loadGlyph's scratch (SFML's m_pixelBuffer)
    bool load_failure_reported_ = false;
};

} // namespace mcrf::render::text
