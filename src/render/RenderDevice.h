#pragma once
// #755: the backend interface (plan-755 §2.2). A backend (src/backend/<name>/) implements it;
// engine code reaches it through RenderContext and never includes a backend header (the
// backend defines render::createDevice(), render/DeviceFactory.h). Device calls are made on the device
// thread only (render/Texture.h states the rule and its exemptions).

#include "render/RenderTypes.h"

#include <functional>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace mcrf::platform { class Window; }

namespace mcrf::render {

struct DeviceError : std::runtime_error { using std::runtime_error::runtime_error; };
struct ShaderError : DeviceError { using DeviceError::DeviceError; };   // what() is the info log

class RenderDevice {
public:
    virtual ~RenderDevice() = default;
    // Evaluated on first call: probing the GPU needs a context, which needs a display (#451).
    // Callable from any thread (immutable once known): a Texture made off the device thread
    // checks its size against max_texture_size without touching the device.
    virtual const Caps& caps() const = 0;

    // Textures. createTexture throws DeviceError when the texture cannot be made.
    virtual TextureHandle createTexture(const TextureDesc&) = 0;
    virtual void destroyTexture(TextureHandle) = 0;
    virtual mcrf::Vector2u textureSize(TextureHandle) const = 0;
    // RGBA8, rows top to bottom, `region` in texels with a top-left origin; row_bytes is the
    // source stride. Contents change between submissions only.
    virtual void upload(TextureHandle, mcrf::IntRect region, const std::uint8_t* rgba,
                        std::size_t row_bytes) = 0;
    // Synchronous. Throw DeviceError when !caps().readback or the read fails.
    virtual Image read(TextureHandle, mcrf::IntRect region) = 0;
    virtual Image readBackbuffer(SurfaceId) = 0;

    // Shaders: fragment source in caps().shader_dialect. Throws ShaderError with the info log.
    virtual ShaderHandle createShader(std::string_view fragment_source) = 0;
    virtual void destroyShader(ShaderHandle) = 0;

    // Surfaces (#731 B6, plan-731 9.1): one per window. `window` is the platform window the
    // surface presents on (this build's platform::createWindow() made it, open); null makes an
    // offscreen surface of `offscreen_size`, whose buffer is created when a pass first draws
    // into it (#451: making a surface needs no display). A device that cannot present on a
    // window, or on another one, throws DeviceError. destroySurface() before the window closes;
    // its frames must all have been submitted.
    virtual SurfaceId createSurface(platform::Window* window, mcrf::Vector2u offscreen_size) = 0;
    virtual void destroySurface(SurfaceId) = 0;

    // Frames: runs the passes in order (post-order, see Frame), each from its start: clear the
    // whole target if the pass says so (else keep its contents), set its view, then its draws
    // in order; a pass with a null target draws into frame.surface's backbuffer. Never nested.
    // A texture, shader or target a command names stays alive until submit returns
    // (render/RenderContext.h: RECORDED USES). Errors here are internal ones: the context
    // validates what a caller can get wrong when it records.
    virtual void submit(const Frame&) = 0;
    // The surface's size: its window's, or the offscreen size. Never creates anything (#451).
    virtual mcrf::Vector2u backbufferSize(SurfaceId) const = 0;
    // Make the surface's backbuffer ready to be drawn into (an offscreen one is created here,
    // #451). Throws DeviceError when it cannot be. The context calls it when a backbuffer pass
    // opens, so the failure is reported where the pass is asked for, not at submit.
    virtual void acquireBackbuffer(SurfaceId) = 0;
    // Show the surface's backbuffer (a window's: swap; an offscreen one: nothing), with the swap
    // interval `interval` (#732 S5a: 1 waits for the vblank, 0 does not; the engine gives the
    // window that paces the frame its vsync and every other window 0, so N windows do not wait
    // for N vblanks). It never sleeps for the frame limit: the engine does, once per frame.
    virtual void present(SurfaceId, int interval) = 0;

    // The composite slot (3D, §2.6). Only when caps().native_gl.
    virtual unsigned nativeTexture(TextureHandle) = 0;                  // GL name, for sampling
    // Run raw GL at once, between submissions (RenderContext::runNative submits what it has
    // recorded first), on the device's GL context with `target`'s framebuffer bound (a render
    // target, or null for `surface`'s backbuffer). The contract, on every backend (#583): GL state
    // that gl_work changes or leaves behind never reaches a later draw of the device, whether
    // gl_work returns or throws; gl_work starts from no promised state beyond the bound
    // framebuffer, and sets whatever it relies on. How a backend keeps it is its own: the SDL3 backend
    // saves nothing and sets every piece of state it relies on at the start of each pass and
    // after gl_work. A device without caps().native_gl throws DeviceError.
    virtual void runNative(SurfaceId surface, TextureHandle target,
                           const std::function<void()>& gl_work) = 0;
};

} // namespace mcrf::render
