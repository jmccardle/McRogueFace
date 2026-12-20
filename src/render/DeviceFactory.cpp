#include "render/DeviceFactory.h"
#include "backend/sfml/SfmlDevice.h"   // the one engine include of a backend header

namespace mcrf::render {

std::unique_ptr<RenderDevice> createDevice(std::function<sf::RenderTarget&()> backbuffer) {
    // Desktop: SFML. Web: the same backend over the SDL2 shim (plan-755 §4, option A).
    return std::make_unique<SfmlDevice>(std::move(backbuffer));
}

} // namespace mcrf::render
