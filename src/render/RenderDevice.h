#pragma once
// #755: the backend interface (plan-755 §2.2). A backend (src/backend/<name>/) implements it;
// engine code reaches it through RenderContext and never includes a backend header (the one
// exception is the factory, render/DeviceFactory.cpp). Device calls are made on the device
// thread only (render/Texture.h states the rule and its exemptions).

#include "render/RenderTypes.h"

#include <functional>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace sf { class RenderTarget; class Drawable; }   // the text hatch below; gone by S7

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
    virtual Image readBackbuffer() = 0;

    // Shaders: fragment source in caps().shader_dialect. Throws ShaderError with the info log.
    virtual ShaderHandle createShader(std::string_view fragment_source) = 0;
    virtual void destroyShader(ShaderHandle) = 0;

    // Frames: runs the passes in order (post-order, see Frame). Never nested.
    virtual void submit(const Frame&) = 0;
    virtual mcrf::Vector2u backbufferSize() const = 0;
    virtual void present() = 0;

    // The composite slot (3D, §2.6). Only when caps().native_gl.
    virtual unsigned nativeTexture(TextureHandle) = 0;                  // GL name, for sampling
    virtual void runNative(const std::function<void()>& gl_work) = 0;   // backend state saved/restored

    // ---- Immediate mode (S1-S7; S8 makes RenderContext deferred and these go) -----------
    // RenderContext is the only caller, on the device thread. A target is a render-target
    // handle, or null for the backbuffer. Passes nest (a cache drawn while its parent's pass
    // is open); the context brackets each with begin/end and restores the outer one's view.
    //
    // Start drawing into `target`: clear the whole of it first if `clear` is given (else keep
    // its contents), then draw in `view`.
    virtual void beginPassImmediate(TextureHandle target, const std::optional<mcrf::Color>& clear,
                                    const View& view) = 0;
    // Later draws into `target` (whose pass is open) use `view`.
    virtual void setViewImmediate(TextureHandle target, const View& view) = 0;
    // The pass on `target` is complete: what was drawn becomes what sampling it reads.
    virtual void endPassImmediate(TextureHandle target) = 0;
    // One draw into `target`, executed at once in its pass's view: `vertices` is a triangle
    // list of cmd.vertex_count vertices (cmd.first_vertex is ignored), `uniforms` holds
    // cmd.uniforms.count values (cmd.uniforms.first is ignored).
    virtual void drawImmediate(TextureHandle target, const DrawCmd& cmd, const Vertex* vertices,
                               const Uniform* uniforms) = 0;
    // runNative() inside the pass on `target`, with the backend's state saved, restored and
    // its cache reset afterwards (#583).
    virtual void runNativeImmediate(TextureHandle target, const std::function<void()>& gl_work) = 0;

    // ---- Migration hatch for text (until S7: sf::Text draws itself on an SFML target) ------
    // The backend object behind `target` (null: the backbuffer), in its pass's view.
    virtual sf::RenderTarget& legacyTarget(TextureHandle target) = 0;
    // An SFML drawable drawn at once into `target` under `transform`, with `blend`.
    virtual void drawLegacyDrawable(TextureHandle target, const sf::Drawable& drawable,
                                    const Affine2D& transform, Blend blend) = 0;
};

} // namespace mcrf::render
