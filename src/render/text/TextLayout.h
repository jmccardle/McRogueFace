#pragma once
// #755 S7: laid-out text (plan-755 §2.4): the glyph quads of a string in a Font, and its
// bounds, built on the CPU. Ported from SFML 2.6 sf::Text (ensureGeometryUpdate, addGlyphQuad,
// findCharacterPos, the setters' change rules); see THIRD_PARTY_LICENSES.md for the zlib notice.
// It replaces sf::Text, without sf::Transformable: the owner keeps the placement and passes it
// to draw() (a Caption's position and baseline shift, a widget label's position).
//
// TEXT IS UTF-8 (#477). setString() takes the UTF-8 bytes the engine holds (what came from a
// Python str) and string() gives the same bytes back; they are decoded to code points here,
// with mcrf::utf8::next_codepoint (a malformed byte is one U+FFFD glyph). Nothing else
// crosses: there is no other way in, so no call site can hand it Latin-1 or a widened string.
//
// PIXEL PARITY. The geometry is sf::Text's, operation for operation: the same quads (each glyph
// padded by 1 px in place and in its page), the same pen (kerning with the autohinter deltas,
// tabs as four spaces, letter and line spacing factors), the same bounds. The glyphs are asked
// of the Font in sf::Text's order (a 'x', a space, then per character the kerning pair and the
// glyph, the outline glyph before the fill), and only when the geometry is needed (localBounds(),
// draw(), as sf::Text built it lazily), so the Font's pages fill as they did under SFML (the
// pages depend on that order: GlyphCache.h). Styles (bold, italic, underline, strike-through)
// are not ported: no engine text uses them.
//
// THREADS. Laying out and measuring are CPU work, on any thread, with no display (#451). draw()
// is on the device thread: it realises the font's page texture.

#include "render/RenderTypes.h"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace mcrf::render {
class RenderContext;
}

namespace mcrf::render::text {

class Font;

class TextLayout {
public:
    TextLayout() = default;

    // The font (shared: a TextLayout keeps its font alive). Null: nothing is laid out.
    void setFont(std::shared_ptr<Font> font);
    const std::shared_ptr<Font>& font() const { return font_; }

    void setString(const std::string& utf8);
    const std::string& string() const { return utf8_; }

    void setCharacterSize(unsigned size);            // px; sf::Text's default is 30
    unsigned characterSize() const { return size_; }
    void setOutlineThickness(float thickness);       // px; 0: no outline
    float outlineThickness() const { return outline_thickness_; }
    void setFillColor(mcrf::Color c);
    mcrf::Color fillColor() const { return fill_; }
    void setOutlineColor(mcrf::Color c);
    mcrf::Color outlineColor() const { return outline_color_; }
    void setLetterSpacing(float factor);             // 1: the font's own spacing
    void setLineSpacing(float factor);

    // sf::Text::getLocalBounds: the ink box, the outline included, in text space (the first
    // baseline at y = characterSize()). Lays the text out if it changed.
    mcrf::FloatRect localBounds() const;
    // sf::Text::getGlobalBounds for a text placed by `placement`: the box of the transformed
    // corners (sf::Transform::transformRect).
    mcrf::FloatRect globalBounds(const Affine2D& placement) const;
    // sf::Text::findCharacterPos without the placement: the pen before code point `index`
    // (clamped to the length), in text space.
    mcrf::Vector2f findCharacterPos(std::size_t index) const;
    // #479: the pen advance of the widest line (glyph advances and kerning, trailing spaces
    // included, outline excluded): findCharacterPos at each line's end.
    float advance() const;
    // #820: the distance from one line's baseline to the next (the font's line spacing at
    // characterSize() times the line-spacing factor): what a newline moves the pen down by.
    float lineAdvance() const;

    // The quads (triangle lists, uv in texels of the font's page for characterSize()).
    const std::vector<Vertex>& vertices() const { ensureGeometry(); return vertices_; }
    const std::vector<Vertex>& outlineVertices() const { ensureGeometry(); return outline_vertices_; }

    // Draw under ctx.transform() * placement with `blend`: the outline, then the fill, each as
    // the triangle list it is (RenderContext::drawList: sf::Text drew its arrays through the
    // GPU transform whatever their size). Device thread.
    void draw(RenderContext& ctx, const Affine2D& placement, Blend blend = Blend::Alpha) const;

private:
    void ensureGeometry() const;

    std::shared_ptr<Font> font_;
    std::string utf8_;
    std::u32string codepoints_;
    unsigned size_ = 30;
    float letter_spacing_ = 1.f;
    float line_spacing_ = 1.f;
    mcrf::Color fill_ = mcrf::Color(255, 255, 255);
    mcrf::Color outline_color_ = mcrf::Color(0, 0, 0);
    float outline_thickness_ = 0.f;

    mutable std::vector<Vertex> vertices_;
    mutable std::vector<Vertex> outline_vertices_;
    mutable mcrf::FloatRect bounds_;
    mutable bool need_update_ = false;
};

} // namespace mcrf::render::text
