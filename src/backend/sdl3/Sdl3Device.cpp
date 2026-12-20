// Sdl3Device.cpp -- the SDL3 backend's render device (#731).
//
// B0 SKELETON: a device with no rasterizer, which behaves as the null device does
// (backend/null/NullDevice.cpp): caps() say nothing but textures, a plain texture is a handle
// with a size and no storage (the engine's CPU image is its content), and everything that
// would draw, read or compile throws DeviceError. So `--headless -c` and pure-Python work run;
// a screenshot, a windowed frame, Sprite(snapshot=), Shader() or a Viewport3D raise naming the
// missing rasterizer. Step B4 (plan-731 section 4) replaces this file with the GL 3.3 core /
// GLES 3.0 device.
//
// It defines render::createDevice() (render/DeviceFactory.h) for this build.

#include "render/DeviceFactory.h"
#include "render/RenderDevice.h"
#include "render/Texture.h"   // assertDeviceThread, assertNotRecorded
#include "backend/sdl3/Sdl3Window.h"

#include <string>
#include <unordered_map>

namespace mcrf::render {

namespace {

constexpr const char* kNoRasterizer =
    "the SDL3 backend has no rasterizer yet (#731 step B4): nothing can be drawn, read back or "
    "captured in this build";

[[noreturn]] void refuse(const char* what)
{
    throw DeviceError(std::string(what) + ": " + kNoRasterizer);
}

class Sdl3Device final : public RenderDevice {
public:
    explicit Sdl3Device(mcrf::Vector2u headless_size) : headless_size_(headless_size)
    {
        caps_.rasterizer = false;
        caps_.render_targets = false;
        caps_.readback = false;
        caps_.shaders = false;
        caps_.native_gl = false;
        caps_.max_texture_size = 16384;   // as NullDevice: what a common GPU allows
        caps_.shader_dialect = "";
    }

    const Caps& caps() const override { return caps_; }

    TextureHandle createTexture(const TextureDesc& desc) override
    {
        assertDeviceThread("createTexture");
        if (desc.render_target) refuse("a render target");
        if (desc.size.x == 0 || desc.size.y == 0)
            throw DeviceError("Sdl3Device: a texture of size 0");
        if (desc.size.x > caps_.max_texture_size || desc.size.y > caps_.max_texture_size)
            throw DeviceError("Sdl3Device: " + std::to_string(desc.size.x) + "x" +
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
        assertNotRecorded(h, "upload");
        const mcrf::Vector2u s = size(h, "upload");
        if (region.left < 0 || region.top < 0 || region.width <= 0 || region.height <= 0 ||
            unsigned(region.left + region.width) > s.x || unsigned(region.top + region.height) > s.y)
            throw DeviceError("Sdl3Device::upload: region outside the texture");
        if (!rgba || row_bytes < std::size_t(region.width) * 4)
            throw DeviceError("Sdl3Device::upload: no pixels, or rows shorter than the region");
    }

    Image read(TextureHandle, mcrf::IntRect) override { refuse("read"); }
    Image readBackbuffer() override { refuse("readBackbuffer"); }

    ShaderHandle createShader(std::string_view) override { refuse("a shader"); }
    void destroyShader(ShaderHandle) override
    {
        throw DeviceError("Sdl3Device::destroyShader: this device made no shader");
    }

    void submit(const Frame&) override { assertDeviceThread("submit"); }   // nothing recorded
    mcrf::Vector2u backbufferSize() const override { return headless_size_; }
    void acquireBackbuffer() override { refuse("rendering"); }
    void present() override { refuse("present"); }

    unsigned nativeTexture(TextureHandle) override { refuse("a native GL texture (3D)"); }
    void runNative(TextureHandle, const std::function<void()>&) override
    {
        refuse("native GL work (3D)");
    }

private:
    mcrf::Vector2u size(TextureHandle h, const char* what) const
    {
        auto it = sizes_.find(h.id);
        if (it == sizes_.end())
            throw DeviceError(std::string("Sdl3Device::") + what + ": unknown texture handle");
        return it->second;
    }

    Caps caps_;
    mcrf::Vector2u headless_size_;
    std::unordered_map<std::uint32_t, mcrf::Vector2u> sizes_;
    std::uint32_t next_texture_ = 1;
};

} // namespace

std::unique_ptr<RenderDevice> createDevice(platform::Window* window, mcrf::Vector2u headless_size)
{
    // A window must be this backend's (sdlWindowOf throws otherwise). The B0 device presents
    // nothing on it.
    if (window) (void)platform::sdl3::sdlWindowOf(*window);
    return std::make_unique<Sdl3Device>(headless_size);
}

} // namespace mcrf::render
