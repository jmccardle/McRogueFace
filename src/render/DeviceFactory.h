#pragma once
// #755: makes this build's RenderDevice. The backend this build links defines createDevice()
// (backend/sfml/SfmlDevice.cpp), as it defines platform/Platform.h's createWindow(); no engine
// file includes a backend header (lint rule backend-leak, tools/lint_bindings.py).

#include "render/RenderDevice.h"

#include <memory>

namespace mcrf::render {

// One device per process (#731 B6, plan-731 9.1): it draws on every window's surface
// (RenderDevice::createSurface), so textures, shaders and glyph pages are shared by all of
// them. Nothing here needs a display (#451).
std::unique_ptr<RenderDevice> createDevice();

} // namespace mcrf::render
