// NullDevice.cpp -- the null render device (#755 S12, plan-755 §4): a RenderDevice with no
// rasterizer. Built only by the null backend (cmake -DMCRF_BACKEND=null, `make null`), which
// links no SDL, no GL and no window system.
//
// What it does, by the fallback principle (Capability.h, plan-755 §2.10):
//   * caps(): nothing but textures. rasterizer, render_targets, readback, shaders and
//     native_gl are false; that is how engine code asks.
//   * Plain textures exist as handles with a size and no storage. A texture's pixels are the
//     engine's CPU image (PyTexture keeps one); the device copy only matters to a draw, and
//     nothing is drawn here. Texture.from_bytes(), composite() and friends make their device
//     texture eagerly on the device thread, so this is what lets them work in this build.
//   * Everything that would draw or read pixels throws DeviceError: a render target, a
//     shader, acquireBackbuffer() (so a screenshot, Sprite(snapshot=) or a frame loop that
//     draws fails where it asks for the backbuffer, before anything is recorded), read(),
//     and the composite slot (3D).
//   * Surfaces (#731 B6): offscreen ones only, a size each (the engine's headless window asks
//     it); a window cannot be presented on (NullPlatform cannot open one).
//   * submit() accepts a frame and drops it. A frame can only hold passes the context opened,
//     and every pass needs the backbuffer or a render target, so in practice it is empty.
//
// It also defines render::createDevice() (render/DeviceFactory.h) for this build.

#include "render/DeviceFactory.h"
#include "render/RenderDevice.h"
#include "render/Texture.h"   // assertDeviceThread
#include "render/RenderContext.h"   // RenderContext::assertNotRecorded

#include <string>
#include <unordered_map>

namespace mcrf::render {

namespace {

constexpr const char* kNoRasterizer =
    "this build has no rasterizer (the null backend, MCRF_BACKEND=null): nothing can be drawn, "
    "read back or captured";

[[noreturn]] void refuse(const char* what)
{
    throw DeviceError(std::string(what) + ": " + kNoRasterizer);
}

class NullDevice final : public RenderDevice {
public:
    NullDevice()
    {
        caps_.rasterizer = false;
        caps_.render_targets = false;
        caps_.readback = false;
        caps_.shaders = false;
        caps_.native_gl = false;
        // No storage, so no device limit of its own. A null run stands in for a run on a real
        // device, so it refuses what a common GPU refuses: the limit the engine assumes when
        // it has no device to ask (render/text/GlyphCache.h, kPageLimitNoDevice).
        caps_.max_texture_size = 16384;
        caps_.shader_dialect = "";   // no shaders
    }

    const Caps& caps() const override { return caps_; }

    TextureHandle createTexture(const TextureDesc& desc) override
    {
        assertDeviceThread("createTexture");
        if (desc.render_target) refuse("a render target");
        if (desc.size.x == 0 || desc.size.y == 0)
            throw DeviceError("NullDevice: a texture of size 0");
        if (desc.size.x > caps_.max_texture_size || desc.size.y > caps_.max_texture_size)
            throw DeviceError("NullDevice: " + std::to_string(desc.size.x) + "x" +
                              std::to_string(desc.size.y) + " exceeds the maximum texture size " +
                              std::to_string(caps_.max_texture_size));
        const TextureHandle h{next_texture_++};
        sizes_.emplace(h.id, desc.size);
        return h;
    }

    void destroyTexture(TextureHandle h) override
    {
        assertDeviceThread("destroyTexture");
        sizes_.erase(h.id);
    }

    mcrf::Vector2u textureSize(TextureHandle h) const override { return size(h, "textureSize"); }

    void upload(TextureHandle h, mcrf::IntRect region, const std::uint8_t* rgba,
                std::size_t row_bytes) override
    {
        assertDeviceThread("upload");
        RenderContext::assertNotRecorded(h, "upload");
        const mcrf::Vector2u s = size(h, "upload");
        if (region.left < 0 || region.top < 0 || region.width <= 0 || region.height <= 0 ||
            unsigned(region.left + region.width) > s.x || unsigned(region.top + region.height) > s.y)
            throw DeviceError("NullDevice::upload: region outside the texture");
        if (!rgba || row_bytes < std::size_t(region.width) * 4)
            throw DeviceError("NullDevice::upload: no pixels, or rows shorter than the region");
        // Nothing stored: the engine's CPU image is the texture's content.
    }

    Image read(TextureHandle, mcrf::IntRect) override { refuse("read"); }
    Image readBackbuffer(SurfaceId) override { refuse("readBackbuffer"); }

    ShaderHandle createShader(std::string_view) override { refuse("a shader"); }
    void destroyShader(ShaderHandle) override
    {
        // No shader can have been made (createShader throws).
        throw DeviceError("NullDevice::destroyShader: this device made no shader");
    }

    SurfaceId createSurface(platform::Window* window, mcrf::Vector2u offscreen_size) override
    {
        assertDeviceThread("createSurface");
        // NullPlatform's window cannot be opened, so the engine never has one to give.
        if (window) throw DeviceError("NullDevice: the null backend has no window to present on");
        const SurfaceId id{next_surface_++};
        surfaces_.emplace(id.id, offscreen_size);
        return id;
    }
    void destroySurface(SurfaceId id) override
    {
        assertDeviceThread("destroySurface");
        if (surfaces_.erase(id.id) == 0)
            throw DeviceError("NullDevice::destroySurface: no surface has id " + std::to_string(id.id));
    }
    void submit(const Frame&) override { assertDeviceThread("submit"); }   // dropped
    mcrf::Vector2u backbufferSize(SurfaceId id) const override
    {
        auto it = surfaces_.find(id.id);
        if (it == surfaces_.end())
            throw DeviceError("NullDevice::backbufferSize: no surface has id " + std::to_string(id.id));
        return it->second;
    }
    void acquireBackbuffer(SurfaceId) override { refuse("rendering"); }
    void present(SurfaceId, int) override { refuse("present"); }

    unsigned nativeTexture(TextureHandle) override { refuse("a native GL texture (3D)"); }
    void runNative(SurfaceId, TextureHandle, const std::function<void()>&) override
    {
        refuse("native GL work (3D)");
    }

private:
    mcrf::Vector2u size(TextureHandle h, const char* what) const
    {
        auto it = sizes_.find(h.id);
        if (it == sizes_.end())
            throw DeviceError(std::string("NullDevice::") + what + ": unknown texture handle");
        return it->second;
    }

    Caps caps_;
    std::unordered_map<std::uint32_t, mcrf::Vector2u> sizes_;
    std::unordered_map<std::uint32_t, mcrf::Vector2u> surfaces_;   // offscreen surfaces' sizes
    std::uint32_t next_texture_ = 1, next_surface_ = 1;
};

} // namespace

std::unique_ptr<RenderDevice> createDevice()
{
    return std::make_unique<NullDevice>();
}

} // namespace mcrf::render
