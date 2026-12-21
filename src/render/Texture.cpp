#include "render/Texture.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <unordered_set>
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
    // Every live RenderContext's recorded uses (#755 S8, #731 B6). Written on the device thread
    // (recording is), read by reset() and collectReleased() on any: under the mutex.
    std::vector<detail::RecordedUses*> contexts;
    bool used(std::uint32_t id) const {
        for (const auto* c : contexts) if (c->used.count(id)) return true;
        return false;
    }
    bool usedShader(std::uint32_t id) const {
        for (const auto* c : contexts) if (c->used_shaders.count(id)) return true;
        return false;
    }
    bool written(std::uint32_t id) const {
        for (const auto* c : contexts) if (c->written.count(id)) return true;
        return false;
    }
    bool writtenSurface(std::uint32_t id) const {
        for (const auto* c : contexts) if (c->written_surfaces.count(id)) return true;
        return false;
    }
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
    for (auto* c : r.contexts) {   // they named the previous device's objects
        c->used.clear();
        c->written.clear();
        c->used_shaders.clear();
        c->written_surfaces.clear();
    }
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
        // One still named by a recorded command of any context stays queued until that command
        // is submitted.
        auto take = [](auto& queue, auto& out, auto busy) {
            std::size_t keep = 0;
            for (auto h : queue) {
                if (busy(h.id)) queue[keep++] = h;
                else out.push_back(h);
            }
            queue.resize(keep);
        };
        take(r.released, doomed, [&r](std::uint32_t id) { return r.used(id); });
        take(r.released_shaders, doomed_shaders, [&r](std::uint32_t id) { return r.usedShader(id); });
        device = r.device;
    }
    for (TextureHandle h : doomed) device->destroyTexture(h);
    for (ShaderHandle h : doomed_shaders) device->destroyShader(h);
}

namespace {
void requireRecordingThread(const Registry& r, const char* what) {
#ifndef NDEBUG
    if (r.device && r.thread != std::this_thread::get_id()) {
        std::fprintf(stderr, "mcrogueface: render::%s off the device thread (#755: recording is "
                             "on the device thread)\n", what);
        std::abort();
    }
#else
    (void)r; (void)what;
#endif
}
} // namespace

namespace detail {

void attachRecordedUses(RecordedUses* uses) {
    auto& r = registry();
    std::lock_guard<std::mutex> lock(r.mutex);
    r.contexts.push_back(uses);
}

void detachRecordedUses(RecordedUses* uses) {
    auto& r = registry();
    std::lock_guard<std::mutex> lock(r.mutex);
    r.contexts.erase(std::remove(r.contexts.begin(), r.contexts.end(), uses), r.contexts.end());
}

void noteUse(RecordedUses& uses, TextureHandle h) {
    if (!h) return;
    auto& r = registry();
    std::lock_guard<std::mutex> lock(r.mutex);
    requireRecordingThread(r, "noteRecordedUse");
    uses.used.insert(h.id);
}

void noteUse(RecordedUses& uses, ShaderHandle h) {
    if (!h) return;
    auto& r = registry();
    std::lock_guard<std::mutex> lock(r.mutex);
    requireRecordingThread(r, "noteRecordedUse");
    uses.used_shaders.insert(h.id);
}

void noteWrite(RecordedUses& uses, TextureHandle h) {
    if (!h) return;
    auto& r = registry();
    std::lock_guard<std::mutex> lock(r.mutex);
    requireRecordingThread(r, "noteRecordedWrite");
    uses.used.insert(h.id);
    uses.written.insert(h.id);
}

void noteWrite(RecordedUses& uses, SurfaceId s) {
    auto& r = registry();
    std::lock_guard<std::mutex> lock(r.mutex);
    requireRecordingThread(r, "noteRecordedWrite");
    uses.written_surfaces.insert(s.id);
}

void clearUses(RecordedUses& uses) {
    auto& r = registry();
    std::lock_guard<std::mutex> lock(r.mutex);
    requireRecordingThread(r, "noteSubmitted");
    uses.used.clear();
    uses.written.clear();
    uses.used_shaders.clear();
    uses.written_surfaces.clear();
}

bool hasUse(const RecordedUses& uses, TextureHandle h) {
    auto& r = registry();
    std::lock_guard<std::mutex> lock(r.mutex);
    return h && uses.used.count(h.id) != 0;
}

bool hasWrite(const RecordedUses& uses, TextureHandle h) {
    auto& r = registry();
    std::lock_guard<std::mutex> lock(r.mutex);
    return h && uses.written.count(h.id) != 0;
}

bool anyUse(TextureHandle h) {
    auto& r = registry();
    std::lock_guard<std::mutex> lock(r.mutex);
    return h && r.used(h.id);
}

bool anyUse(ShaderHandle h) {
    auto& r = registry();
    std::lock_guard<std::mutex> lock(r.mutex);
    return h && r.usedShader(h.id);
}

bool anyWrite(TextureHandle h) {
    auto& r = registry();
    std::lock_guard<std::mutex> lock(r.mutex);
    return h && r.written(h.id);
}

bool anyWrite(SurfaceId s) {
    auto& r = registry();
    std::lock_guard<std::mutex> lock(r.mutex);
    return r.writtenSurface(s.id);
}

} // namespace detail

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
        // Off the device thread, or named by a recorded, unsubmitted command (#755 S8): queued
        // for collectReleased(), which runs after the submit.
        if (r.thread != std::this_thread::get_id() || r.used(h.id)) {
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
        if (r.thread != std::this_thread::get_id() || r.usedShader(h.id)) {
            r.released_shaders.push_back(h);
            return;
        }
        device = r.device;
    }
    device->destroyShader(h);
}

} // namespace mcrf::render
