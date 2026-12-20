// #755 S7: the engine font, ported from SFML 2.6 sf::Font (loadFromFile, getGlyph, loadGlyph,
// getKerning, getLineSpacing, setCurrentSize). SFML is (c) Laurent Gomila, zlib licence: see
// THIRD_PARTY_LICENSES.md.
#include "render/text/Font.h"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_GLYPH_H
#include FT_OUTLINE_H
#include FT_BITMAP_H
#include FT_STROKER_H

#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace mcrf::render::text {

Font::Font(const std::string& path) : path_(path)
{
    const auto fail = [&](const char* why) {
        if (stroker_) FT_Stroker_Done(stroker_);
        if (face_) FT_Done_Face(face_);
        if (library_) FT_Done_FreeType(library_);
        stroker_ = nullptr; face_ = nullptr; library_ = nullptr;
        throw std::runtime_error("failed to load font \"" + path + "\" (" + why + ")");
    };
    FT_Library library;
    if (FT_Init_FreeType(&library) != 0) fail("failed to initialize FreeType");
    library_ = library;
    FT_Face face;
    if (FT_New_Face(library_, path.c_str(), 0, &face) != 0) fail("failed to create the font face");
    face_ = face;
    FT_Stroker stroker;
    if (FT_Stroker_New(library_, &stroker) != 0) fail("failed to create the stroker");
    stroker_ = stroker;
    if (FT_Select_Charmap(face_, FT_ENCODING_UNICODE) != 0) fail("failed to set the Unicode character set");
    family_ = face_->family_name ? face_->family_name : std::string();
}

Font::~Font()
{
    if (stroker_) FT_Stroker_Done(stroker_);
    if (face_) FT_Done_Face(face_);
    if (library_) FT_Done_FreeType(library_);
}

bool Font::setCurrentSize(unsigned size)
{
    // FT_Set_Pixel_Sizes is expensive: only when the size changes.
    const FT_UShort current = face_->size->metrics.x_ppem;
    if (current != size) return FT_Set_Pixel_Sizes(face_, 0, size) == FT_Err_Ok;
    return true;
}

const Glyph& Font::glyph(std::uint32_t codepoint, unsigned size, bool bold, float outline_thickness)
{
    auto& glyphs = cache_.page(size).glyphs;
    const std::uint64_t k = GlyphCache::key(outline_thickness, bold, FT_Get_Char_Index(face_, codepoint));
    auto it = glyphs.find(k);
    if (it != glyphs.end()) return it->second;
    Glyph g = loadGlyph(codepoint, size, bold, outline_thickness);
    return glyphs.emplace(k, g).first->second;
}

Glyph Font::loadGlyph(std::uint32_t codepoint, unsigned size, bool bold, float outline_thickness)
{
    Glyph glyph;
    const auto failed = [&](const char* what) {
        if (!load_failure_reported_) {
            load_failure_reported_ = true;
            std::fprintf(stderr, "mcrogueface: font \"%s\": could not %s U+%04X at %u px; it draws as "
                         "nothing (reported once per font)\n", path_.c_str(), what, unsigned(codepoint), size);
        }
        return glyph;
    };
    if (!setCurrentSize(size)) return failed("set the size for");

    FT_Int32 flags = FT_LOAD_TARGET_NORMAL | FT_LOAD_FORCE_AUTOHINT;
    if (outline_thickness != 0) flags |= FT_LOAD_NO_BITMAP;
    if (FT_Load_Char(face_, codepoint, flags) != 0) return failed("load");

    FT_Glyph glyphDesc;
    if (FT_Get_Glyph(face_->glyph, &glyphDesc) != 0) return failed("load");

    // Bold and outline, on the outline (the best quality)
    const FT_Pos weight = 1 << 6;
    const bool outline = (glyphDesc->format == FT_GLYPH_FORMAT_OUTLINE);
    if (outline) {
        if (bold) {
            FT_OutlineGlyph outlineGlyph = reinterpret_cast<FT_OutlineGlyph>(glyphDesc);
            FT_Outline_Embolden(&outlineGlyph->outline, weight);
        }
        if (outline_thickness != 0) {
            FT_Stroker_Set(stroker_, static_cast<FT_Fixed>(outline_thickness * static_cast<float>(1 << 6)),
                           FT_STROKER_LINECAP_ROUND, FT_STROKER_LINEJOIN_ROUND, 0);
            FT_Glyph_Stroke(&glyphDesc, stroker_, true);
        }
    }

    // Rasterise. From here on read the FT_Glyph data through bitmapGlyph->root only.
    if (FT_Glyph_To_Bitmap(&glyphDesc, FT_RENDER_MODE_NORMAL, 0, 1) != 0) {
        FT_Done_Glyph(glyphDesc);   // (SFML read it as a bitmap regardless)
        return failed("rasterise");
    }
    FT_BitmapGlyph bitmapGlyph = reinterpret_cast<FT_BitmapGlyph>(glyphDesc);
    FT_Bitmap& bitmap = bitmapGlyph->bitmap;

    // Bold on the bitmap (the fallback); a bitmap glyph has no outline to stroke.
    if (!outline) {
        if (bold) FT_Bitmap_Embolden(library_, &bitmap, weight, weight);
        if (outline_thickness != 0 && !load_failure_reported_) {
            load_failure_reported_ = true;
            std::fprintf(stderr, "mcrogueface: font \"%s\": U+%04X is a bitmap glyph and has no outline "
                         "to draw (reported once per font)\n", path_.c_str(), unsigned(codepoint));
        }
    }

    glyph.advance = static_cast<float>(bitmapGlyph->root.advance.x >> 16);
    if (bold) glyph.advance += static_cast<float>(weight) / static_cast<float>(1 << 6);
    glyph.lsbDelta = static_cast<int>(face_->glyph->lsb_delta);
    glyph.rsbDelta = static_cast<int>(face_->glyph->rsb_delta);

    unsigned width = bitmap.width;
    unsigned height = bitmap.rows;
    if ((width > 0) && (height > 0)) {
        // A little padding, so that filtering does not bleed neighbours in.
        const unsigned padding = 2;
        width += 2 * padding;
        height += 2 * padding;

        GlyphCache::Page& page = cache_.page(size);
        glyph.textureRect = cache_.findRect(page, width, height);
        glyph.textureRect.left += static_cast<int>(padding);
        glyph.textureRect.top += static_cast<int>(padding);
        glyph.textureRect.width -= static_cast<int>(2 * padding);
        glyph.textureRect.height -= static_cast<int>(2 * padding);

        glyph.bounds.left = static_cast<float>(bitmapGlyph->left);
        glyph.bounds.top = static_cast<float>(-bitmapGlyph->top);
        glyph.bounds.width = static_cast<float>(bitmap.width);
        glyph.bounds.height = static_cast<float>(bitmap.rows);

        // Transparent white, then the glyph's coverage in alpha.
        buffer_.resize(std::size_t(width) * height * 4);
        for (std::size_t i = 0; i < buffer_.size(); i += 4) {
            buffer_[i] = 255; buffer_[i + 1] = 255; buffer_[i + 2] = 255; buffer_[i + 3] = 0;
        }
        const std::uint8_t* pixels = bitmap.buffer;
        if (bitmap.pixel_mode == FT_PIXEL_MODE_MONO) {
            for (unsigned y = padding; y < height - padding; ++y) {
                for (unsigned x = padding; x < width - padding; ++x) {
                    const std::size_t index = x + std::size_t(y) * width;
                    buffer_[index * 4 + 3] = ((pixels[(x - padding) / 8]) & (1 << (7 - ((x - padding) % 8)))) ? 255 : 0;
                }
                pixels += bitmap.pitch;
            }
        } else {
            for (unsigned y = padding; y < height - padding; ++y) {
                for (unsigned x = padding; x < width - padding; ++x) {
                    const std::size_t index = x + std::size_t(y) * width;
                    buffer_[index * 4 + 3] = pixels[x - padding];
                }
                pixels += bitmap.pitch;
            }
        }

        // Into the page, at the padded rectangle. A glyph that did not fit got SFML's
        // (0, 0, 2, 2), and SFML wrote the first 2x2 pixels of the buffer (padding: transparent
        // white) over the white square there; so does this.
        const unsigned x = static_cast<unsigned>(glyph.textureRect.left) - padding;
        const unsigned y = static_cast<unsigned>(glyph.textureRect.top) - padding;
        const unsigned w = static_cast<unsigned>(glyph.textureRect.width) + 2 * padding;
        const unsigned h = static_cast<unsigned>(glyph.textureRect.height) + 2 * padding;
        cache_.write(page, x, y, w, h, buffer_.data());
    }

    FT_Done_Glyph(glyphDesc);
    return glyph;
}

float Font::kerning(std::uint32_t first, std::uint32_t second, unsigned size, bool bold)
{
    if (first == 0 || second == 0) return 0.f;
    if (!setCurrentSize(size)) return 0.f;

    const FT_UInt index1 = FT_Get_Char_Index(face_, first);
    const FT_UInt index2 = FT_Get_Char_Index(face_, second);

    // The autohinter's side bearing deltas (FT_LOAD_FORCE_AUTOHINT)
    const float firstRsbDelta = static_cast<float>(glyph(first, size, bold).rsbDelta);
    const float secondLsbDelta = static_cast<float>(glyph(second, size, bold).lsbDelta);

    FT_Vector kerning;
    kerning.x = kerning.y = 0;
    if (FT_HAS_KERNING(face_)) FT_Get_Kerning(face_, index1, index2, FT_KERNING_UNFITTED, &kerning);

    // Bitmap fonts: already in pixels
    if (!FT_IS_SCALABLE(face_)) return static_cast<float>(kerning.x);

    // FT_KERNING_UNFITTED is not on the 64 grid: floor
    return std::floor((secondLsbDelta - firstRsbDelta + static_cast<float>(kerning.x) + 32) / static_cast<float>(1 << 6));
}

float Font::lineSpacing(unsigned size)
{
    if (!setCurrentSize(size)) return 0.f;
    return static_cast<float>(face_->size->metrics.height) / static_cast<float>(1 << 6);
}

} // namespace mcrf::render::text
