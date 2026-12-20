#pragma once
// #755 S12: the SFML backend's own window type, for its device. platform::Window (Platform.h)
// is the engine's interface and names no backend type; createDevice() (SfmlDevice.cpp) needs
// the sf::RenderWindow behind the window SfmlPlatform.cpp made, which this returns.

#include "backend/sfml/Convert.h"   // SFML (or the web shim)
#include "platform/Platform.h"

namespace mcrf::platform::sfml {

// The sf::RenderWindow behind `window`. Throws std::logic_error when `window` was not made by
// this backend's createWindow() (one backend per build: it always is).
sf::RenderWindow& renderWindowOf(Window& window);

} // namespace mcrf::platform::sfml
