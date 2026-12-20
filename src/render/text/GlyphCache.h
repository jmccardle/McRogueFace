#pragma once
// #755 S7: the glyph pages of one font (plan-755 §2.4). Ported from SFML 2.6 sf::Font (its
// Page, findGlyphRect and the page half of loadGlyph): see THIRD_PARTY_LICENSES.md for the
// zlib notice of the code this is derived from.
//
// PIXEL PARITY. A page is packed exactly as SFML packed it, so its bytes are SFML's to the last
// bit (compared page by page against SFML 2.6 in the #755 U3 spike):
//   - one page per character size, 128x128 to start, transparent white with an opaque white
//     2x2 square at the top-left (SFML reserved it for underlines); rows start at y = 3;
//   - a glyph is its bitmap with 2 px of transparent white padding all round, put in the first
//     row whose height it fills 70-100% of (the best such ratio, first one winning ties) with
//     room left, else in a new row 10% taller than it;
//   - when no row fits, the page doubles in both directions (while that stays within the
//     device's maximum texture size): the old pixels keep their place and the new area is
//     transparent BLACK (SFML's new texture was uninitialised GL storage, which is zeroed);
//   - pages are sampled with linear filtering (sf::Font is smooth by default).
// What the pages hold therefore depends on the ORDER glyphs are first asked for (a glyph's
// place, and when a page grows), exactly as it did in SFML. TextLayout asks for glyphs in the
// order sf::Text did, at the moments sf::Text did (when its geometry or bounds are needed).
//
// THREADS. The pixels are a CPU image (packing never touches the device), so text is laid out
// and measured on any thread and without a display (#451). The device texture of a page is
// made, grown and uploaded on the device thread, lazily, when the page is first drawn after a
// change (texture(), the render::Texture lazy-realise rule in render/Texture.h). A page whose
// texture a recorded, unsubmitted draw samples is never written in place (#755 S8, deferred
// frames): it gets a new texture, and the old one lives until the submit. Like sf::Font,
// a GlyphCache is not itself locked: one thread at a time (the engine's mcrfpy.lock() rule).

#include "render/RenderTypes.h"
#include "render/Texture.h"

#include <cstdint>
#include <map>
#include <vector>

namespace mcrf::render::text {

// sf::Glyph: how to draw one glyph and how far it moves the pen.
struct Glyph {
    float advance = 0.f;           // to the next glyph, px
    int lsbDelta = 0;              // the autohinter's left side bearing change, 26.6
    int rsbDelta = 0;              // ... and right
    mcrf::FloatRect bounds;        // the bitmap relative to the pen on the baseline
    mcrf::IntRect textureRect;     // the bitmap in its page, texels (padding excluded)
};

class GlyphCache {
public:
    // The cache key of a glyph: SFML's combine(outline, bold, glyph index).
    static std::uint64_t key(float outline_thickness, bool bold, std::uint32_t glyph_index);

    // The page of `size`, made on first use (as sf::Font::loadPage).
    struct Row {
        unsigned width = 0;   // used so far
        unsigned top;
        unsigned height;
        Row(unsigned t, unsigned h) : top(t), height(h) {}
    };
    struct Page {
        std::map<std::uint64_t, Glyph> glyphs;
        mcrf::Image pixels;              // RGBA8, the page's contents
        std::vector<Row> rows;
        unsigned nextRow = 3;
        // The device side: realised by texture() on the device thread.
        Texture texture;
        mcrf::Vector2u texture_size{0, 0};
        bool dirty = false;              // pixels changed in dirty_rect since the last upload
        mcrf::IntRect dirty_rect;
        Page();
    };
    Page& page(unsigned size);
    bool hasPage(unsigned size) const { return pages_.count(size) != 0; }

    // sf::Font::findGlyphRect: a place for a width x height box (padding included) on `page`,
    // growing it when needed. When the page cannot grow (the device's maximum texture size),
    // reports once on stderr and returns SFML's (0, 0, 2, 2): the glyph then draws as a
    // smear of the white square instead of failing the whole text, as it did under SFML.
    mcrf::IntRect findRect(Page& page, unsigned width, unsigned height);
    // Copy a width x height RGBA box into `page` at (x, y) (the box was placed by findRect).
    void write(Page& page, unsigned x, unsigned y, unsigned width, unsigned height,
               const std::uint8_t* rgba);

    // On the device thread: the device texture of the page of `size`, made, grown and
    // uploaded as needed. Throws DeviceError (no device, the page is larger than the device
    // allows, ...).
    TextureHandle texture(unsigned size);

    // The largest page, px: the device's maximum texture size once a device exists and a
    // display is there to ask it (#451), else kPageLimitNoDevice. Bounds never depend on it;
    // only where a glyph goes once pages reach it.
    static unsigned pageLimit();
    static constexpr unsigned kPageLimitNoDevice = 16384;

private:
    std::map<unsigned, Page> pages_;
    bool full_reported_ = false;
};

} // namespace mcrf::render::text
