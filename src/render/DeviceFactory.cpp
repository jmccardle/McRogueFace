#include "render/DeviceFactory.h"
#include "platform/Platform.h"
#include "backend/sfml/SfmlDevice.h"   // the one engine include of a backend header

namespace mcrf::render {

std::unique_ptr<RenderDevice> createDevice(platform::Window* window, mcrf::Vector2u headless_size) {
    // Desktop: SFML. Web: the same backend over the SDL2 shim (plan-755 §4, option A).
    return std::make_unique<SfmlDevice>(window ? &window->renderWindow() : nullptr, headless_size);
}

} // namespace mcrf::render
