#pragma once
// #755 S11: the backend library drawing render_context_probe's cases directly, as the reference
// the engine's RenderContext and device are compared against byte for byte (TestHooks.cpp).
//
// Declared here in engine types; the backend this build links defines them
// (backend/sfml/SfmlTestHooks.cpp: SFML's own RenderTexture, Sprite, BlendMode and Transform,
// spelled out independently of SfmlDevice). Test-hooks builds only (MCRF_TEST_HOOKS).
//
// Each draws into a new render texture of `size`, cleared with `bg`, and returns its pixels.
// A device-side failure (no render texture) throws std::runtime_error.

#include "Common.h"
#include "render/Image.h"
#include "render/RenderTypes.h"
#include "render/RenderDevice.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace mcrf::testhooks::reference {

// An untextured triangle list under the transform `xf`.
mcrf::Image triangles(mcrf::Vector2u size, mcrf::Color bg, const render::Vertex* vertices,
                      std::size_t count, const render::Affine2D& xf);

// A triangle list textured with `rgba` (tex_size, packed rows), under the blend state `blend`.
mcrf::Image texturedList(mcrf::Vector2u size, mcrf::Color bg, const render::Vertex* vertices,
                         std::size_t count, render::Blend blend, const std::uint8_t* rgba,
                         mcrf::Vector2u tex_size);

// A sprite of `src` from the texture `rgba`, at `pos`, scaled by `scale`, rotated by `degrees`
// about `pos`, tinted `color`.
mcrf::Image sprite(mcrf::Vector2u size, mcrf::Color bg, const std::uint8_t* rgba,
                   mcrf::Vector2u tex_size, mcrf::IntRect src, mcrf::Vector2f pos,
                   mcrf::Vector2f scale, float degrees, mcrf::Color color);

// #731 T5: leave the render target `target` of `device` unreadable, as a target whose storage
// was lost is: its texture's storage is redefined as 0x0, so the framebuffer it is attached to
// is incomplete. The device still believes the target has its size. Called on the device
// thread. Throws std::runtime_error when the backend has no read that such a target can fail
// (the SFML backend reads a texture's pixels with glGetTexImage, never through its framebuffer).
void make_unreadable(render::RenderDevice& device, render::TextureHandle target);

// #731 B6: a window's surface whose platform window is freed before the surface is destroyed,
// as GameEngine::cleanup() does when destroySurface() fails, on a device and windows of the
// probe's own (never the engine's; each new device makes its own GL context, and none is left
// current afterwards). Device thread. Throws std::runtime_error when the backend has no such
// case to test.
struct WindowGoneReport {
    std::string acquire_error;   // acquireBackbuffer()'s DeviceError on that surface ("": none)
    std::string texture_error;   // createTexture()'s: the context's home window has gone
    bool recovered = false;      // after destroySurface(), a texture uploads and reads back
    bool torn_down = false;      // a device whose home window was freed first was destroyed
};
WindowGoneReport window_gone();

} // namespace mcrf::testhooks::reference
