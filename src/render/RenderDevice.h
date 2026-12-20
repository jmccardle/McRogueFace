#pragma once
// #755: the backend interface (plan-755 §2.2). A backend (src/backend/<name>/) implements it;
// engine code reaches it through RenderContext and never includes a backend header (the one
// exception is the factory, render/DeviceFactory.cpp). Device calls are made on the device
// thread only (render/Texture.h states the rule and its exemptions).

#include "render/RenderTypes.h"

#include <functional>
#include <stdexcept>
#include <string_view>

namespace sf { class RenderTarget; class RenderTexture; class Texture; class Drawable; class Shader; }   // the migration hatches below; gone by S8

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

    // ---- Migration hatch (S1-S7): immediate mode on targets the engine still owns as SFML
    // objects. RenderContext is the only caller. S5 turns those targets into device textures
    // and S8 makes the context deferred; then these go.
    //
    // One draw, executed at once on `target` in that target's current view: `vertices` is a
    // triangle list of cmd.vertex_count vertices (cmd.first_vertex is ignored), `uniforms`
    // holds cmd.uniforms.count values (cmd.uniforms.first is ignored).
    virtual void drawLegacy(sf::RenderTarget& target, const DrawCmd& cmd, const Vertex* vertices,
                            const Uniform* uniforms) = 0;
    // An SFML drawable (text until S7, render-texture sprites until S5) drawn at once on
    // `target` under `transform`, with `blend` and an optional SFML shader (until S6).
    virtual void drawLegacyDrawable(sf::RenderTarget& target, const sf::Drawable& drawable,
                                    const Affine2D& transform, Blend blend, const sf::Shader* shader) = 0;
    // runNative on `target`'s GL context, with the backend's state of that target saved,
    // restored and its cache reset afterwards (#583).
    virtual void runNativeLegacy(sf::RenderTarget& target, const std::function<void()>& gl_work) = 0;
    // The backend render texture behind a render-target handle, for the engine code that
    // still opens a legacyPass on it, clears and displays it (the scene transition's two
    // snapshots) until S5 gives targets passes of their own. Throws DeviceError for a handle
    // that is not a render target. Valid until the handle is destroyed.
    virtual sf::RenderTexture& legacyRenderTexture(TextureHandle) = 0;
    // The backend texture behind a handle, for the draw paths that still draw sf::Sprite and
    // sf::RenderStates on a legacy target until they move onto RenderContext. Valid until the
    // handle is destroyed.
    virtual const sf::Texture& legacyTexture(TextureHandle) = 0;
    // The pixels of a target the engine still owns as an SFML object (a render texture, or the
    // window): screenshots, Sprite(snapshot=), the test hooks. S5 makes those device targets
    // and read() replaces this. Throws DeviceError when the read fails.
    virtual Image readLegacy(sf::RenderTarget& target) = 0;
};

} // namespace mcrf::render
