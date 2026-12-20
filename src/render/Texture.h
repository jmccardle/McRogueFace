#pragma once
// #755: owning device textures from engine code (plan-755 §2.2), and the device-thread rule.
//
// THE DEVICE THREAD. Device calls are made on one thread: the one that registered the device
// (GameEngine's main thread). SFML hides this by giving every thread its own GL context; the
// single-context backends to come (SDL3 + GLES, SDL_GPU) will not. So engine objects that
// can be made on another thread (a Texture built under mcrfpy.lock(), #755 U1) keep their CPU
// data and create their device object on the device thread, on first use ("lazy realise"),
// and give it back through the device thread too (destroy() below queues it).
// SfmlDevice checks the rule in debug builds (assertDeviceThread). Exempt: caps() (immutable
// once known, any thread). Rendering itself (passes, draws, readback) happens on the device
// thread only: a render asked for on another thread -- a screenshot or Sprite(snapshot=) from
// a thread holding mcrfpy.lock() -- is handed to the device thread and waited for
// (GameEngine::runOnDeviceThread, S5).

#include "render/RenderDevice.h"

#include <cstdint>
#include <utility>

namespace mcrf::render {

// The engine's device, for objects that outlive a frame (textures). GameEngine registers it
// when it makes it (on the device thread) and unregisters it before destroying it; nullptr
// when none. Registration also drops textures queued for the previous device.
RenderDevice* currentDevice();
void setCurrentDevice(RenderDevice* device);
// True on the thread that registered the current device (false when there is none).
bool onDeviceThread();
// Debug builds: abort with a message naming `what` when called off the device thread while a
// device is registered. Release builds: nothing.
void assertDeviceThread(const char* what);
// On the device thread: destroy the textures that were released on other threads. Called
// before each texture is made and at the start of every frame; a no-op elsewhere.
void collectReleasedTextures();

// A device texture, owned: destroyed with its owner. Move-only. Made on the device thread
// (create()); released from any thread: at once on the device thread, otherwise queued for
// collectReleasedTextures(). One that outlives its device (a texture held by a static past
// engine shutdown) releases nothing: the device freed it already.
class Texture {
public:
    Texture() = default;
    // createTexture on the current device. Throws DeviceError (no device, or the device's own).
    static Texture create(const TextureDesc& desc);
    ~Texture() { reset(); }
    Texture(Texture&& o) noexcept : handle_(o.handle_), generation_(o.generation_) { o.handle_ = {}; }
    Texture& operator=(Texture&& o) noexcept;
    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;

    TextureHandle handle() const { return handle_; }
    explicit operator bool() const { return bool(handle_); }
    // The device this texture lives on: currentDevice(), checked to be the one that made it.
    // Throws DeviceError when that device is gone.
    RenderDevice& device() const;
    void reset();

private:
    TextureHandle handle_;
    std::uint64_t generation_ = 0;   // which registration of the device made it
};

// A render target (plan-755 §2.2, S5): a device texture made with render_target = true, owned.
// Drawn into through RenderContext::beginPass(target, clear, view) and sampled by its handle
// (draw(), drawTexture(), render::Sprite) like any texture, with a top-left origin: the device
// hides how its rows are stored. Its size is kept here, so asking for it needs no device call.
class Target {
public:
    Target() = default;
    Target(Target&& o) noexcept : texture_(std::move(o.texture_)), size_(o.size_) { o.size_ = {0, 0}; }
    Target& operator=(Target&& o) noexcept {
        if (this != &o) { texture_ = std::move(o.texture_); size_ = o.size_; o.size_ = {0, 0}; }
        return *this;
    }
    // Throws DeviceError (no device, a zero size, or the device's own failure).
    static Target create(mcrf::Vector2u size, Filter filter = Filter::Nearest);

    TextureHandle handle() const { return texture_.handle(); }
    mcrf::Vector2u size() const { return size_; }
    explicit operator bool() const { return bool(texture_); }
    void reset() { texture_.reset(); size_ = {0, 0}; }

private:
    Texture texture_;
    mcrf::Vector2u size_{0, 0};
};

} // namespace mcrf::render
