#include "render/Texture.h"

#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <vector>

namespace mcrf::render {

namespace {
// One registration at a time. Textures are released from any thread, so the registry is
// guarded; it is touched once per texture made or released and once per frame, never per draw.
struct Registry {
    std::mutex mutex;
    RenderDevice* device = nullptr;
    std::uint64_t generation = 0;            // bumped by every registration
    std::thread::id thread;                  // the device thread
    std::vector<TextureHandle> released;     // released off the device thread, not yet destroyed
    std::vector<ShaderHandle> released_shaders;   // the same for shaders
};
Registry& registry() {
    static Registry* r = new Registry;   // never destroyed: a static texture may outlive main()
    return *r;
}
} // namespace

RenderDevice* currentDevice() {
    auto& r = registry();
    std::lock_guard<std::mutex> lock(r.mutex);
    return r.device;
}

void setCurrentDevice(RenderDevice* device) {
    auto& r = registry();
    std::lock_guard<std::mutex> lock(r.mutex);
    r.device = device;
    ++r.generation;
    r.thread = device ? std::this_thread::get_id() : std::thread::id{};
    r.released.clear();   // the previous device's: it frees them itself
    r.released_shaders.clear();
}

bool onDeviceThread() {
    auto& r = registry();
    std::lock_guard<std::mutex> lock(r.mutex);
    return r.device && r.thread == std::this_thread::get_id();
}

void assertDeviceThread(const char* what) {
#ifndef NDEBUG
    auto& r = registry();
    std::lock_guard<std::mutex> lock(r.mutex);
    if (r.device && r.thread != std::this_thread::get_id()) {
        std::fprintf(stderr,
                     "mcrogueface: render device call %s off the device thread (#755: device "
                     "calls are made on the thread that created the device)\n", what);
        std::abort();
    }
#else
    (void)what;
#endif
}

void collectReleased() {
    auto& r = registry();
    std::vector<TextureHandle> doomed;
    std::vector<ShaderHandle> doomed_shaders;
    RenderDevice* device;
    {
        std::lock_guard<std::mutex> lock(r.mutex);
        if (!r.device || r.thread != std::this_thread::get_id()) return;
        if (r.released.empty() && r.released_shaders.empty()) return;
        doomed.swap(r.released);
        doomed_shaders.swap(r.released_shaders);
        device = r.device;
    }
    for (TextureHandle h : doomed) device->destroyTexture(h);
    for (ShaderHandle h : doomed_shaders) device->destroyShader(h);
}

Texture Texture::create(const TextureDesc& desc) {
    collectReleased();
    auto& r = registry();
    RenderDevice* device;
    std::uint64_t generation;
    {
        std::lock_guard<std::mutex> lock(r.mutex);
        if (!r.device) throw DeviceError("no render device: a texture needs the engine's device");
        device = r.device;
        generation = r.generation;
    }
    Texture t;
    t.handle_ = device->createTexture(desc);
    t.generation_ = generation;
    return t;
}

Target Target::create(mcrf::Vector2u size, Filter filter) {
    TextureDesc desc;
    desc.size = size;
    desc.filter = filter;
    desc.render_target = true;
    Target t;
    t.texture_ = Texture::create(desc);
    t.size_ = size;
    return t;
}

Texture& Texture::operator=(Texture&& o) noexcept {
    if (this != &o) {
        reset();
        handle_ = o.handle_;
        generation_ = o.generation_;
        o.handle_ = {};
    }
    return *this;
}

RenderDevice& Texture::device() const {
    auto& r = registry();
    std::lock_guard<std::mutex> lock(r.mutex);
    if (!r.device || r.generation != generation_)
        throw DeviceError("render::Texture: the device that made this texture is gone");
    return *r.device;
}

void Texture::reset() {
    if (!handle_) return;
    const TextureHandle h = handle_;
    handle_ = {};
    auto& r = registry();
    RenderDevice* device;
    {
        std::lock_guard<std::mutex> lock(r.mutex);
        if (!r.device || r.generation != generation_) return;   // its device freed it
        if (r.thread != std::this_thread::get_id()) {
            r.released.push_back(h);
            return;
        }
        device = r.device;
    }
    device->destroyTexture(h);
}

// ---- Shaders ------------------------------------------------------------------------------

Shader Shader::create(std::string_view fragment_source) {
    collectReleased();
    auto& r = registry();
    RenderDevice* device;
    std::uint64_t generation;
    {
        std::lock_guard<std::mutex> lock(r.mutex);
        if (!r.device) throw DeviceError("no render device: a shader needs the engine's device");
        device = r.device;
        generation = r.generation;
    }
    Shader s;
    s.handle_ = device->createShader(fragment_source);   // throws ShaderError / DeviceError
    s.generation_ = generation;
    return s;
}

Shader& Shader::operator=(Shader&& o) noexcept {
    if (this != &o) {
        reset();
        handle_ = o.handle_;
        generation_ = o.generation_;
        o.handle_ = {};
    }
    return *this;
}

void Shader::reset() {
    if (!handle_) return;
    const ShaderHandle h = handle_;
    handle_ = {};
    auto& r = registry();
    RenderDevice* device;
    {
        std::lock_guard<std::mutex> lock(r.mutex);
        if (!r.device || r.generation != generation_) return;   // its device freed it
        if (r.thread != std::this_thread::get_id()) {
            r.released_shaders.push_back(h);
            return;
        }
        device = r.device;
    }
    device->destroyShader(h);
}

} // namespace mcrf::render
