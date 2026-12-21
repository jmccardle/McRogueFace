#pragma once
// #755: backend #1, RenderDevice over SFML 2.6 (plan-755 §2.2). On the web it compiles over
// the SDL2 shim (platform/SDL2Types.h), which implements the subset of sf:: used here
// (option A, §4). Only src/backend/sfml/ and src/platform/ may name sf:: (lint backend-leak);
// only SfmlDevice.cpp includes this header. It also defines render::createDevice()
// (render/DeviceFactory.h), so no engine file includes a backend header (#755 S11).

#include "backend/sfml/Convert.h"   // SFML (or the web shim), and toSf()/fromSf()
#include "render/RenderDevice.h"

#include <functional>
#include <optional>
#include <memory>
#include <string>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace mcrf::render {

class SfmlDevice final : public RenderDevice {
public:
    // Surfaces (#731 B6): one on a window (SFML makes a GL context per window; this backend
    // presents on one), and any number offscreen: a render texture each, created when a pass
    // first draws into it (#451: the engine checks for a display before it renders).
    SfmlDevice();
    ~SfmlDevice() override;

    const Caps& caps() const override;

    TextureHandle createTexture(const TextureDesc&) override;
    void destroyTexture(TextureHandle) override;
    mcrf::Vector2u textureSize(TextureHandle) const override;
    void upload(TextureHandle, mcrf::IntRect region, const std::uint8_t* rgba,
                std::size_t row_bytes) override;
    Image read(TextureHandle, mcrf::IntRect region) override;
    Image readBackbuffer(SurfaceId) override;

    ShaderHandle createShader(std::string_view fragment_source) override;
    void destroyShader(ShaderHandle) override;

    SurfaceId createSurface(platform::Window* window, mcrf::Vector2u offscreen_size) override;
    void destroySurface(SurfaceId) override;
    void submit(const Frame&) override;
    mcrf::Vector2u backbufferSize(SurfaceId) const override;
    void acquireBackbuffer(SurfaceId) override;
    void present(SurfaceId) override;

    unsigned nativeTexture(TextureHandle) override;
    void runNative(SurfaceId surface, TextureHandle target,
                   const std::function<void()>& gl_work) override;

private:
    struct TextureSlot {
        std::unique_ptr<sf::Texture> texture;      // a plain texture, or
        std::unique_ptr<sf::RenderTexture> target; // a render target (its texture is target->getTexture())
        Origin origin = Origin::TopLeft;           // BottomLeft: drawOn turns texture coordinates
        const sf::Texture& sampled() const { return target ? target->getTexture() : *texture; }
    };
    const TextureSlot& slot(TextureHandle, const char* what) const;
    TextureSlot& slot(TextureHandle h, const char* what) {
        return const_cast<TextureSlot&>(static_cast<const SfmlDevice*>(this)->slot(h, what));
    }
    // A program and its uniform names by interned id, resolved once per program (the name
    // table is shared and locked; a draw reads this cache only). SFML caches each name's GL
    // location per program itself (sf::Shader::getUniformLocation; the web shim the same).
    struct ShaderSlot {
        std::unique_ptr<sf::Shader> program;
        std::unordered_map<std::uint32_t, std::string> names;
        const std::string& name(std::uint32_t id);
    };
    ShaderSlot& shader(ShaderHandle, const char* what);
    void drawOn(sf::RenderTarget& target, const DrawCmd& cmd, const Vertex* vertices,
                const Uniform* uniforms);
    struct SurfaceSlot {
        sf::RenderWindow* window = nullptr;           // a window's surface, or
        mcrf::Vector2u size;                          // an offscreen one of this size,
        std::unique_ptr<sf::RenderTexture> offscreen; // made on first use
    };
    const SurfaceSlot& surface(SurfaceId, const char* what) const;
    SurfaceSlot& surface(SurfaceId s, const char* what) {
        return const_cast<SurfaceSlot&>(static_cast<const SfmlDevice*>(this)->surface(s, what));
    }
    // The surface's window, or its offscreen render texture (created here on first use).
    sf::RenderTarget& backbuffer(SurfaceId, const char* what);
    // The backend target a handle names: `surface`'s backbuffer for null, else a render
    // target's texture (DeviceError for a plain texture or an unknown handle).
    sf::RenderTarget& targetOf(SurfaceId surface, TextureHandle h, const char* what);

    std::unordered_map<std::uint32_t, SurfaceSlot> surfaces_;
    std::uint32_t next_surface_ = 1;
    mutable std::once_flag caps_once_;   // caps() may be first called off the device thread
    mutable std::unique_ptr<Caps> caps_;
    std::unordered_map<std::uint32_t, TextureSlot> textures_;
    std::unordered_map<std::uint32_t, ShaderSlot> shaders_;
    std::vector<Vertex> turned_;   // drawOn's scratch: vertices of a BottomLeft texture's draw
    std::uint32_t next_texture_ = 1, next_shader_ = 1;
};

} // namespace mcrf::render
