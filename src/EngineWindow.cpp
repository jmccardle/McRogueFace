// EngineWindow.cpp -- the Python half of a window's lifetime (#731 B6). See EngineWindow.h.
#include "EngineWindow.h"
#include "ViewMapping.h"   // #730

#include <algorithm>

#include <cmath>

namespace mcrf {

EngineWindow::~EngineWindow()
{
    releasePython();
    if (serial) unregister_wrapper(serial);   // a no-op once the interpreter is gone
}

void EngineWindow::syncIdentityPin(bool pinned)
{
    identity_pin.sync(pinned, serial);
}

void EngineWindow::releasePython()
{
    if (python_alive()) {
        Py_CLEAR(on_focus);
        Py_CLEAR(on_unfocus);
    } else {   // the interpreter is gone, and the objects with it
        on_focus = on_unfocus = nullptr;
    }
    identity_pin.release();
}

// #732 S5a: the view code below moved here from GameEngine unchanged; it reads only this window.

mcrf::Vector2u EngineWindow::renderSize() const
{
    // Headless there is no platform window: the device's offscreen surface is this size.
    return platform ? platform->size() : offscreen_size;
}

// #755 S5: the letterboxing of every viewport mode, as fractions of the target, computed as
// sf::View::setViewport was given them (gameViewFor() rounds them to pixels as SFML did).
mcrf::FloatRect EngineWindow::viewportFraction(mcrf::Vector2u windowSize) const
{
    switch (viewport_mode) {
        case ViewportMode::Center: {
            // 1:1 pixels, centered in window
            float viewportWidth = std::min(static_cast<float>(game_resolution.x), static_cast<float>(windowSize.x));
            float viewportHeight = std::min(static_cast<float>(game_resolution.y), static_cast<float>(windowSize.y));

            // Floor offsets to ensure integer pixel alignment
            float offsetX = std::floor((windowSize.x - viewportWidth) / 2.0f);
            float offsetY = std::floor((windowSize.y - viewportHeight) / 2.0f);

            return mcrf::FloatRect(
                offsetX / windowSize.x,
                offsetY / windowSize.y,
                viewportWidth / windowSize.x,
                viewportHeight / windowSize.y
            );
        }

        case ViewportMode::Stretch:
            // Fill entire window, ignore aspect ratio
            return mcrf::FloatRect(0, 0, 1, 1);

        case ViewportMode::Fit: {
            // Maintain aspect ratio with black bars
            float windowAspect = static_cast<float>(windowSize.x) / windowSize.y;
            float gameAspect = static_cast<float>(game_resolution.x) / game_resolution.y;

            float viewportWidth, viewportHeight;
            float offsetX = 0, offsetY = 0;

            if (windowAspect > gameAspect) {
                // Window is wider - black bars on sides
                // Calculate viewport size in pixels and floor for pixel-perfect scaling
                float pixelHeight = static_cast<float>(windowSize.y);
                float pixelWidth = std::floor(pixelHeight * gameAspect);

                viewportHeight = 1.0f;
                viewportWidth = pixelWidth / windowSize.x;
                offsetX = (1.0f - viewportWidth) / 2.0f;
            } else {
                // Window is taller - black bars on top/bottom
                // Calculate viewport size in pixels and floor for pixel-perfect scaling
                float pixelWidth = static_cast<float>(windowSize.x);
                float pixelHeight = std::floor(pixelWidth / gameAspect);

                viewportWidth = 1.0f;
                viewportHeight = pixelHeight / windowSize.y;
                offsetY = (1.0f - viewportHeight) / 2.0f;
            }

            return mcrf::FloatRect(offsetX, offsetY, viewportWidth, viewportHeight);
        }
    }
    return mcrf::FloatRect(0, 0, 1, 1);
}

render::View EngineWindow::gameViewFor(mcrf::Vector2u target) const
{
    // The game resolution, centred on whole-pixel coordinates for pixel-perfect rendering:
    // centre floor(res / 2), size res (the world's left edge is centre - size / 2, which is
    // where ViewMapping.h puts it too).
    const float w = static_cast<float>(game_resolution.x), h = static_cast<float>(game_resolution.y);
    const float cx = std::floor(game_resolution.x / 2.0f), cy = std::floor(game_resolution.y / 2.0f);
    const mcrf::FloatRect vp = viewportFraction(target);
    // Rounded as SFML's RenderTarget::getViewport rounds a view's fractional viewport.
    const mcrf::IntRect px(static_cast<int>(0.5f + target.x * vp.left),
                           static_cast<int>(0.5f + target.y * vp.top),
                           static_cast<int>(0.5f + target.x * vp.width),
                           static_cast<int>(0.5f + target.y * vp.height));
    return {mcrf::FloatRect(cx - w / 2.f, cy - h / 2.f, w, h), px};
}

mcrf::Vector2f EngineWindow::windowToGameCoords(const mcrf::Vector2f& windowPos) const
{
    return mcrf::pixelToCoords(windowPos, gameView());
}

mcrf::Vector2f EngineWindow::gameToWindowCoords(const mcrf::Vector2f& gamePos) const
{
    return mcrf::coordsToPixel(gamePos, gameView());
}

void EngineWindow::updateViewport()
{
    overlay.resize(renderSize());   // #730: the overlay spans the window, in window pixels
}

} // namespace mcrf
