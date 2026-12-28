// #755 S7: laid-out text, ported from SFML 2.6 sf::Text (ensureGeometryUpdate, addGlyphQuad,
// findCharacterPos and the setters). SFML is (c) Laurent Gomila, zlib licence: see
// THIRD_PARTY_LICENSES.md.
#include "render/text/TextLayout.h"
#include "render/text/Font.h"
#include "render/RenderContext.h"
#include "render/Geometry.h"
#include "Utf8.h"

#include <algorithm>
#include <cmath>

namespace mcrf::render::text {

namespace {

// sf::Text's addGlyphQuad (no italic shear: no engine text is italic).
void addGlyphQuad(std::vector<Vertex>& vertices, mcrf::Vector2f position, mcrf::Color color, const Glyph& glyph)
{
    const float padding = 1.0;

    const float left = glyph.bounds.left - padding;
    const float top = glyph.bounds.top - padding;
    const float right = glyph.bounds.left + glyph.bounds.width + padding;
    const float bottom = glyph.bounds.top + glyph.bounds.height + padding;

    const float u1 = static_cast<float>(glyph.textureRect.left) - padding;
    const float v1 = static_cast<float>(glyph.textureRect.top) - padding;
    const float u2 = static_cast<float>(glyph.textureRect.left + glyph.textureRect.width) + padding;
    const float v2 = static_cast<float>(glyph.textureRect.top + glyph.textureRect.height) + padding;

    vertices.push_back(Vertex({position.x + left, position.y + top}, color, {u1, v1}));
    vertices.push_back(Vertex({position.x + right, position.y + top}, color, {u2, v1}));
    vertices.push_back(Vertex({position.x + left, position.y + bottom}, color, {u1, v2}));
    vertices.push_back(Vertex({position.x + left, position.y + bottom}, color, {u1, v2}));
    vertices.push_back(Vertex({position.x + right, position.y + top}, color, {u2, v1}));
    vertices.push_back(Vertex({position.x + right, position.y + bottom}, color, {u2, v2}));
}

} // namespace

void TextLayout::setFont(std::shared_ptr<Font> font)
{
    if (font_ != font) {
        font_ = std::move(font);
        need_update_ = true;
    }
}

void TextLayout::setString(const std::string& utf8)
{
    if (utf8 == utf8_) return;
    utf8_ = utf8;
    codepoints_.clear();
    for (std::size_t i = 0; i < utf8_.size();) codepoints_.push_back(mcrf::utf8::next_codepoint(utf8_, i));
    need_update_ = true;
}

void TextLayout::setCharacterSize(unsigned size)
{
    if (size_ != size) {
        size_ = size;
        need_update_ = true;
    }
}

void TextLayout::setOutlineThickness(float thickness)
{
    if (thickness != outline_thickness_) {
        outline_thickness_ = thickness;
        need_update_ = true;
    }
}

void TextLayout::setLetterSpacing(float factor)
{
    if (letter_spacing_ != factor) {
        letter_spacing_ = factor;
        need_update_ = true;
    }
}

void TextLayout::setLineSpacing(float factor)
{
    if (line_spacing_ != factor) {
        line_spacing_ = factor;
        need_update_ = true;
    }
}

// A colour change recolours the built quads in place (sf::Text does; when the geometry is to
// be rebuilt anyway it is skipped).
void TextLayout::setFillColor(mcrf::Color c)
{
    if (c == fill_) return;
    fill_ = c;
    if (!need_update_)
        for (Vertex& v : vertices_) v.color = fill_;
}

void TextLayout::setOutlineColor(mcrf::Color c)
{
    if (c == outline_color_) return;
    outline_color_ = c;
    if (!need_update_)
        for (Vertex& v : outline_vertices_) v.color = outline_color_;
}

mcrf::FloatRect TextLayout::localBounds() const
{
    ensureGeometry();
    return bounds_;
}

mcrf::FloatRect TextLayout::globalBounds(const Affine2D& placement) const
{
    return geom::transformRect(placement, localBounds());
}

// sf::Text::ensureGeometryUpdate.
void TextLayout::ensureGeometry() const
{
    if (!font_) return;
    if (!need_update_) return;
    need_update_ = false;

    vertices_.clear();
    outline_vertices_.clear();
    bounds_ = mcrf::FloatRect();

    if (codepoints_.empty()) return;

    Font& font = *font_;
    const bool isBold = false;

    // sf::Text asks for 'x' (the strike-through offset) before anything else; the order glyphs
    // are first asked for is where they go in the page.
    (void)font.glyph(U'x', size_, isBold);

    float whitespaceWidth = font.glyph(U' ', size_, isBold).advance;
    const float letterSpacing = (whitespaceWidth / 3.f) * (letter_spacing_ - 1.f);
    whitespaceWidth += letterSpacing;
    const float lineSpacing = font.lineSpacing(size_) * line_spacing_;
    float x = 0.f;
    float y = static_cast<float>(size_);

    float minX = static_cast<float>(size_);
    float minY = static_cast<float>(size_);
    float maxX = 0.f;
    float maxY = 0.f;
    std::uint32_t prevChar = 0;
    for (char32_t c : codepoints_) {
        const std::uint32_t curChar = static_cast<std::uint32_t>(c);

        // Skip \r (it drew oddly)
        if (curChar == U'\r') continue;

        x += font.kerning(prevChar, curChar, size_, isBold);
        prevChar = curChar;

        if ((curChar == U' ') || (curChar == U'\n') || (curChar == U'\t')) {
            minX = std::min(minX, x);
            minY = std::min(minY, y);
            switch (curChar) {
                case U' ':  x += whitespaceWidth;     break;
                case U'\t': x += whitespaceWidth * 4; break;
                case U'\n': y += lineSpacing; x = 0;  break;
            }
            maxX = std::max(maxX, x);
            maxY = std::max(maxY, y);
            continue;
        }

        if (outline_thickness_ != 0) {
            const Glyph& glyph = font.glyph(curChar, size_, isBold, outline_thickness_);
            addGlyphQuad(outline_vertices_, {x, y}, outline_color_, glyph);
        }

        const Glyph& glyph = font.glyph(curChar, size_, isBold);
        addGlyphQuad(vertices_, {x, y}, fill_, glyph);

        const float left = glyph.bounds.left;
        const float top = glyph.bounds.top;
        const float right = glyph.bounds.left + glyph.bounds.width;
        const float bottom = glyph.bounds.top + glyph.bounds.height;

        minX = std::min(minX, x + left);
        maxX = std::max(maxX, x + right);
        minY = std::min(minY, y + top);
        maxY = std::max(maxY, y + bottom);

        x += glyph.advance + letterSpacing;
    }

    if (outline_thickness_ != 0) {
        const float outline = std::abs(std::ceil(outline_thickness_));
        minX -= outline;
        maxX += outline;
        minY -= outline;
        maxY += outline;
    }

    bounds_.left = minX;
    bounds_.top = minY;
    bounds_.width = maxX - minX;
    bounds_.height = maxY - minY;
}

// sf::Text::findCharacterPos, in text space (no transform). Unlike the geometry it does not
// skip \r, as SFML did not.
mcrf::Vector2f TextLayout::findCharacterPos(std::size_t index) const
{
    if (!font_) return {};
    Font& font = *font_;
    index = std::min(index, codepoints_.size());
    const bool isBold = false;
    float whitespaceWidth = font.glyph(U' ', size_, isBold).advance;
    const float letterSpacing = (whitespaceWidth / 3.f) * (letter_spacing_ - 1.f);
    whitespaceWidth += letterSpacing;
    const float lineSpacing = font.lineSpacing(size_) * line_spacing_;

    mcrf::Vector2f position;
    std::uint32_t prevChar = 0;
    for (std::size_t i = 0; i < index; ++i) {
        const std::uint32_t curChar = static_cast<std::uint32_t>(codepoints_[i]);
        position.x += font.kerning(prevChar, curChar, size_, isBold);
        prevChar = curChar;
        switch (curChar) {
            case U' ':  position.x += whitespaceWidth;             continue;
            case U'\t': position.x += whitespaceWidth * 4;         continue;
            case U'\n': position.y += lineSpacing; position.x = 0; continue;
        }
        position.x += font.glyph(curChar, size_, isBold).advance + letterSpacing;
    }
    return position;
}

// findCharacterPos at each line end, in one pass: the pen before index i of a single walk is
// exactly findCharacterPos(i) (the same operations in the same order), and the glyphs are asked
// for in the same order as the per-line calls asked for them.
float TextLayout::advance() const
{
    if (!font_) return 0.f;
    Font& font = *font_;
    const bool isBold = false;
    float whitespaceWidth = font.glyph(U' ', size_, isBold).advance;
    const float letterSpacing = (whitespaceWidth / 3.f) * (letter_spacing_ - 1.f);
    whitespaceWidth += letterSpacing;

    float x = 0.f, widest = 0.f;
    std::uint32_t prevChar = 0;
    for (char32_t c : codepoints_) {
        const std::uint32_t curChar = static_cast<std::uint32_t>(c);
        if (curChar == U'\n') widest = std::max(widest, x);
        x += font.kerning(prevChar, curChar, size_, isBold);
        prevChar = curChar;
        switch (curChar) {
            case U' ':  x += whitespaceWidth;     continue;
            case U'\t': x += whitespaceWidth * 4; continue;
            case U'\n': x = 0;                    continue;
        }
        x += font.glyph(curChar, size_, isBold).advance + letterSpacing;
    }
    return std::max(widest, x);
}

float TextLayout::lineAdvance() const
{
    return font_ ? font_->lineSpacing(size_) * line_spacing_ : 0.f;
}

void TextLayout::draw(RenderContext& ctx, const Affine2D& placement, Blend blend) const
{
    ensureGeometry();
    if (!font_ || vertices_.empty() && outline_vertices_.empty()) return;
    const TextureHandle page = font_->pageTexture(size_);
    Pipeline p;
    p.blend = blend;
    auto t = ctx.push(placement);
    if (outline_thickness_ != 0 && !outline_vertices_.empty())
        ctx.drawList(outline_vertices_.data(), outline_vertices_.size(), page, p);
    if (!vertices_.empty())
        ctx.drawList(vertices_.data(), vertices_.size(), page, p);
}

} // namespace mcrf::render::text
