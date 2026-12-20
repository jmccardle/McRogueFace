#pragma once
// #755: makes this build's RenderDevice. DeviceFactory.cpp is the one engine file that
// includes a backend header (lint rule backend-leak, tools/lint_bindings.py).

#include "render/RenderDevice.h"

#include <functional>
#include <memory>

namespace mcrf::render {

// `backbuffer` yields the target a frame is presented on: the window, or the headless
// texture, which is created on first use (#451). It is called only when a backbuffer is
// needed, never here. S9 replaces it with platform::Window.
std::unique_ptr<RenderDevice> createDevice(std::function<sf::RenderTarget&()> backbuffer);

} // namespace mcrf::render
