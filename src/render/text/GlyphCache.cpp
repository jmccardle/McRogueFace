// #755 S7: glyph pages, ported from SFML 2.6 sf::Font (Font::Page::Page, Font::findGlyphRect and
// the page half of Font::loadGlyph). SFML is (c) Laurent Gomila, zlib licence: see
// THIRD_PARTY_LICENSES.md.
#include "render/text/GlyphCache.h"
#include "Display.h"
#include "render/RenderContext.h"   // RenderContext::recordedUse

#include <algorithm>
#include <cstdio>
#include <tuple>
#include <utility>
#include <cstring>
#include <string>

namespace mcrf::render::text {

std::uint64_t GlyphCache::key(float outline_thickness, bool bold, std::uint32_t glyph_index)
{
    std::uint32_t bits;
    std::memcpy(&bits, &outline_thickness, sizeof bits);
    return (static_cast<std::uint64_t>(bits) << 32) | (static_cast<std::uint64_t>(bold) << 31) | glyph_index;
}

// sf::Font::Page::Page: 128x128 transparent white, an opaque white 2x2 square at (0, 0).
GlyphCache::Page::Page() : pixels(mcrf::Vector2u(128, 128), mcrf::Color(255, 255, 255, 0))
{
    for (unsigned x = 0; x < 2; ++x)
        for (unsigned y = 0; y < 2; ++y)
            pixels.setPixel(x, y, mcrf::Color(255, 255, 255, 255));
}

GlyphCache::Page& GlyphCache::page(unsigned size)
{
    auto it = pages_.find(size);
    if (it == pages_.end()) it = pages_.emplace(std::piecewise_construct, std::forward_as_tuple(size),
                                                std::forward_as_tuple()).first;
    return it->second;
}

unsigned GlyphCache::pageLimit()
{
    // Asking the device needs a GL context, which needs a display (#451); without one nothing
    // is drawn, so only the CPU pages (and the bounds, which never depend on this) exist.
    RenderDevice* device = currentDevice();
    if (device && mcrf::display_available()) return device->caps().max_texture_size;
    return kPageLimitNoDevice;
}

mcrf::IntRect GlyphCache::findRect(Page& page, unsigned width, unsigned height)
{
    // The row that fits the glyph best.
    Row* row = nullptr;
    float bestRatio = 0;
    const unsigned pageWidth = page.pixels.size().x;
    for (auto it = page.rows.begin(); it != page.rows.end() && !row; ++it) {
        float ratio = static_cast<float>(height) / static_cast<float>(it->height);
        // Ignore rows that are either too small or too high
        if ((ratio < 0.7f) || (ratio > 1.f)) continue;
        // Enough horizontal space left in the row?
        if (width > pageWidth - it->width) continue;
        if (ratio < bestRatio) continue;
        row = &*it;
        bestRatio = ratio;
    }

    // None: a new row, 10% taller than the glyph.
    if (!row) {
        unsigned rowHeight = height + height / 10;
        while ((page.nextRow + rowHeight >= page.pixels.size().y) || (width >= page.pixels.size().x)) {
            const unsigned w = page.pixels.size().x, h = page.pixels.size().y;
            const unsigned limit = pageLimit();
            if ((w * 2 <= limit) && (h * 2 <= limit)) {
                // Twice the size: the old pixels in place, the new area transparent black.
                mcrf::Image grown(mcrf::Vector2u(w * 2, h * 2), mcrf::Color(0, 0, 0, 0));
                for (unsigned y = 0; y < h; ++y)
                    std::memcpy(grown.pixels() + std::size_t(y) * w * 2 * 4,
                                page.pixels.pixels() + std::size_t(y) * w * 4, std::size_t(w) * 4);
                page.pixels = std::move(grown);
                page.dirty = true;   // texture() sees the size change and uploads it all
                page.dirty_rect = mcrf::IntRect(0, 0, int(w * 2), int(h * 2));
            } else {
                if (!full_reported_) {
                    full_reported_ = true;
                    std::fprintf(stderr, "mcrogueface: a glyph does not fit its font page: the page is "
                                 "already %ux%u, the largest texture this device allows (%u)\n",
                                 w, h, limit);
                }
                return mcrf::IntRect(0, 0, 2, 2);
            }
        }
        page.rows.push_back(Row(page.nextRow, rowHeight));
        page.nextRow += rowHeight;
        row = &page.rows.back();
    }

    // The glyph's rectangle on the row.
    mcrf::IntRect rect(int(row->width), int(row->top), int(width), int(height));
    row->width += width;
    return rect;
}

void GlyphCache::write(Page& page, unsigned x, unsigned y, unsigned width, unsigned height,
                       const std::uint8_t* rgba)
{
    const unsigned pw = page.pixels.size().x;
    for (unsigned r = 0; r < height; ++r)
        std::memcpy(page.pixels.pixels() + (std::size_t(y + r) * pw + x) * 4,
                    rgba + std::size_t(r) * width * 4, std::size_t(width) * 4);
    const mcrf::IntRect box{int(x), int(y), int(width), int(height)};
    if (!page.dirty) {
        page.dirty = true;
        page.dirty_rect = box;
        return;
    }
    const int l = std::min(page.dirty_rect.left, box.left), t = std::min(page.dirty_rect.top, box.top);
    const int r = std::max(page.dirty_rect.left + page.dirty_rect.width, box.left + box.width);
    const int b = std::max(page.dirty_rect.top + page.dirty_rect.height, box.top + box.height);
    page.dirty_rect = mcrf::IntRect(l, t, r - l, b - t);
}

TextureHandle GlyphCache::texture(unsigned size)
{
    Page& p = page(size);
    const mcrf::Vector2u size_px = p.pixels.size();
    // #755 S8: a draw recorded earlier in this frame may sample the page texture. Changing it
    // under that draw (an upload of new glyphs, or growth) would change what the draw sees, so
    // the page gets a new texture holding all its pixels; the old one stays alive until the
    // frame is submitted (its release is queued: RenderContext.h, RECORDED USES), with the
    // size the recorded draw's texel coordinates were made for.
    const bool recorded = p.texture && RenderContext::recordedUse(p.texture.handle());
    if (!p.texture || p.texture_size != size_px || (p.dirty && recorded)) {
        TextureDesc desc;
        desc.size = size_px;
        desc.filter = Filter::Linear;   // sf::Font pages are smooth
        Texture t = Texture::create(desc);
        t.device().upload(t.handle(), mcrf::IntRect(0, 0, int(size_px.x), int(size_px.y)),
                          p.pixels.pixels(), std::size_t(size_px.x) * 4);
        p.texture = std::move(t);
        p.texture_size = size_px;
        p.dirty = false;
    } else if (p.dirty) {
        const mcrf::IntRect& d = p.dirty_rect;
        p.texture.device().upload(p.texture.handle(), d,
                                  p.pixels.pixels() + (std::size_t(d.top) * size_px.x + d.left) * 4,
                                  std::size_t(size_px.x) * 4);
        p.dirty = false;
    }
    return p.texture.handle();
}

} // namespace mcrf::render::text
