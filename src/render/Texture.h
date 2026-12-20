#pragma once
// #755: owning device textures and shaders from engine code (plan-755 §2.2), and the
// device-thread rule.
//
// THE DEVICE THREAD. Device calls are made on one thread: the one that registered the device
// (GameEngine's main thread). SFML hides this by giving every thread its own GL context; the
// single-context backends to come (SDL3 + GLES, SDL_GPU) will not. So engine objects that
// can be made on another thread (a Texture built under mcrfpy.lock(), #755 U1) keep their CPU
// data and create their device object on the device thread, on first use ("lazy realise"),
// and give it back through the device thread too (reset() below queues it). A Shader is not
// realised lazily: its compile error is Shader()'s ValueError, so a Shader() made under
// mcrfpy.lock() on another thread is compiled by the device thread while the holder waits
// (GameEngine::runOnDeviceThread, as a screenshot is).
// SfmlDevice checks the rule in debug builds (assertDeviceThread). Exempt: caps() (immutable
// once known, any thread). Rendering itself (passes, draws, readback) happens on the device
// thread only: a render asked for on another thread -- a screenshot or Sprite(snapshot=) from
// a thread holding mcrfpy.lock() -- is handed to the device thread and waited for
// (GameEngine::runOnDeviceThread, S5).

#include "render/RenderDevice.h"

#include <cstdint>
#include <string_view>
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
// On the device thread: destroy the textures and shaders whose release was queued (released on
// another thread, or on the device thread while a recorded command still named them, below)
// and that no recorded, unsubmitted command names any more. Called before each texture or
// shader is made, at the start of every frame and after every submit (RenderContext); a no-op
// elsewhere.
void collectReleased();

// ---- Recorded uses (#755 S8: the deferred frame) -------------------------------------------
// RenderContext records draws and submits them later (RenderContext.h). Between the two, a
// texture or shader a recorded command names must keep its contents and stay alive. The
// context notes every such use here as it records (a draw's texture and shader, a pass's
// target) and says when it has submitted them; device-thread only, like recording itself.
//   - Release: a Texture/Target/Shader released on the device thread while a recorded command
//     names it is queued instead of destroyed, and collectReleased() destroys it after the
//     submit (so a glyph page that grows mid-frame, a drawable removed by a callback, or a
//     `.shader = None` from a binding never frees what a recorded draw still samples).
//   - Uploads: RenderDevice::upload() into a texture a recorded command samples would change
//     what that draw sees (in immediate mode it saw the old texels). Debug builds abort
//     (assertNotRecorded, called by the device); writers that may meet this (glyph pages)
//     check recordedUse() and write a new texture instead.
//   - Readback: reading a target a recorded pass still has to draw would read stale pixels.
//     Debug builds abort; RenderContext::read() submits first.
void noteRecordedUse(TextureHandle h);
void noteRecordedUse(ShaderHandle h);
void noteRecordedWrite(TextureHandle h);   // a pass's target (implies a use); null: the backbuffer
bool recordedUse(TextureHandle h);
bool recordedUse(ShaderHandle h);
bool recordedWrite(TextureHandle h);
// Every recorded command has been submitted: no texture or shader has a recorded use.
void noteSubmitted();
// Debug builds: abort naming `what` when `h` has a recorded use (an upload into it) or a
// recorded write (a readback of it). Release builds: nothing.
void assertNotRecorded(TextureHandle h, const char* what);
void assertNoRecordedWrite(TextureHandle h, const char* what);

// A device texture, owned: destroyed with its owner. Move-only. Made on the device thread
// (create()); released from any thread: at once on the device thread when no recorded command
// names it, otherwise queued for collectReleased(). One that outlives its device (a texture held by a static past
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

// A device shader program (plan-755 §2.5, S6), owned: destroyed with its owner, released from
// any thread as a Texture is (queued off the device thread; nothing once its device is gone).
// Move-only. Drawn with by putting handle() in a draw's Pipeline, its uniforms snapshotted per
// draw (RenderContext::uniforms); the program object itself holds no per-drawable state.
class Shader {
public:
    Shader() = default;
    // createShader on the current device, on the device thread. Throws ShaderError (the
    // compile failed: what() is the info log) or DeviceError (no device, no shaders, ...).
    static Shader create(std::string_view fragment_source);
    ~Shader() { reset(); }
    Shader(Shader&& o) noexcept : handle_(o.handle_), generation_(o.generation_) { o.handle_ = {}; }
    Shader& operator=(Shader&& o) noexcept;
    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;

    ShaderHandle handle() const { return handle_; }
    explicit operator bool() const { return bool(handle_); }
    void reset();

private:
    ShaderHandle handle_;
    std::uint64_t generation_ = 0;
};

} // namespace mcrf::render
