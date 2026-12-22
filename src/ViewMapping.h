#pragma once
// #730: the mapping between window pixels and a view's coordinates, written out once so every
// backend agrees. SFML's RenderTarget::mapPixelToCoords for an unrotated view (the game view is
// never rotated): the view's world rectangle is spread over its pixel viewport (rounded as
// SFML rounds a fractional one: EngineWindow::gameViewFor), y down. #755 S5: the view is the
// engine's render::View, the one the frame's passes draw in.

#include "Common.h"
#include "render/RenderTypes.h"

namespace mcrf {

// The view's pixel viewport, as floats.
inline mcrf::FloatRect viewportPixels(const mcrf::render::View& view)
{
    const mcrf::IntRect& r = view.viewport_px;
    return mcrf::FloatRect(static_cast<float>(r.left), static_cast<float>(r.top),
                           static_cast<float>(r.width), static_cast<float>(r.height));
}

// A window pixel (taken as SFML takes it: truncated to an integer pixel) to view coordinates.
inline mcrf::Vector2f pixelToCoords(mcrf::Vector2f pixel, const mcrf::render::View& view)
{
    const mcrf::FloatRect px = viewportPixels(view);
    const mcrf::FloatRect& w = view.world;
    const float x = static_cast<float>(static_cast<int>(pixel.x));
    const float y = static_cast<float>(static_cast<int>(pixel.y));
    return mcrf::Vector2f(w.left + (x - px.left) / px.width * w.width,
                          w.top + (y - px.top) / px.height * w.height);
}

// The exact inverse, unrounded: view coordinates to window pixels.
inline mcrf::Vector2f coordsToPixel(mcrf::Vector2f point, const mcrf::render::View& view)
{
    const mcrf::FloatRect px = viewportPixels(view);
    const mcrf::FloatRect& w = view.world;
    return mcrf::Vector2f(px.left + (point.x - w.left) / w.width * px.width,
                          px.top + (point.y - w.top) / w.height * px.height);
}

}  // namespace mcrf
