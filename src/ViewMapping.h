#pragma once
// #730: the mapping between window pixels and a view's coordinates, written out once so every
// backend agrees. SFML's RenderTarget::mapPixelToCoords for an unrotated view (the game view is
// never rotated): the viewport rect in pixels is rounded as SFML rounds it, then the view's
// rectangle (center +- size / 2) is spread over it, y down. Uses only a view's center, size and
// viewport, which every backend's View stores the same way; never a backend's View transform
// (SDL2's has no y flip, the headless one is the identity) or its mapPixelToCoords.

#include "Common.h"

namespace mcrf {

// The view's viewport in pixels of a target of `target` size, rounded as SFML's
// RenderTarget::getViewport rounds it.
inline mcrf::FloatRect viewportPixels(const sf::View& view, mcrf::Vector2u target)
{
    const mcrf::FloatRect vp = view.getViewport();
    return mcrf::FloatRect(static_cast<float>(static_cast<int>(0.5f + target.x * vp.left)),
                         static_cast<float>(static_cast<int>(0.5f + target.y * vp.top)),
                         static_cast<float>(static_cast<int>(0.5f + target.x * vp.width)),
                         static_cast<float>(static_cast<int>(0.5f + target.y * vp.height)));
}

// A window pixel (taken as SFML takes it: truncated to an integer pixel) to view coordinates.
inline mcrf::Vector2f pixelToCoords(mcrf::Vector2f pixel, const sf::View& view, mcrf::Vector2u target)
{
    const mcrf::FloatRect px = viewportPixels(view, target);
    const mcrf::Vector2f c = view.getCenter(), s = view.getSize();
    const float x = static_cast<float>(static_cast<int>(pixel.x));
    const float y = static_cast<float>(static_cast<int>(pixel.y));
    return mcrf::Vector2f((c.x - s.x / 2.f) + (x - px.left) / px.width * s.x,
                        (c.y - s.y / 2.f) + (y - px.top) / px.height * s.y);
}

// The exact inverse, unrounded: view coordinates to window pixels.
inline mcrf::Vector2f coordsToPixel(mcrf::Vector2f point, const sf::View& view, mcrf::Vector2u target)
{
    const mcrf::FloatRect px = viewportPixels(view, target);
    const mcrf::Vector2f c = view.getCenter(), s = view.getSize();
    return mcrf::Vector2f(px.left + (point.x - (c.x - s.x / 2.f)) / s.x * px.width,
                        px.top + (point.y - (c.y - s.y / 2.f)) / s.y * px.height);
}

}  // namespace mcrf
