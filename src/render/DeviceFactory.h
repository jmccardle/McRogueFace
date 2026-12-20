#pragma once
// #755: makes this build's RenderDevice. The backend this build links defines createDevice()
// (backend/sfml/SfmlDevice.cpp), as it defines platform/Platform.h's createWindow(); no engine
// file includes a backend header (lint rule backend-leak, tools/lint_bindings.py).

#include "render/RenderDevice.h"

#include <memory>

namespace mcrf::platform { class Window; }

namespace mcrf::render {

// The device presents on `window`'s backbuffer, or, with no window (--headless), on an
// offscreen backbuffer of `headless_size` that it creates when a pass first draws into it
// (#451: nothing here needs a display).
std::unique_ptr<RenderDevice> createDevice(platform::Window* window, mcrf::Vector2u headless_size);

} // namespace mcrf::render
