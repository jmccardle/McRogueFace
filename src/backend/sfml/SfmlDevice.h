#pragma once
// #755: backend #1, RenderDevice over SFML 2.6 (plan-755 §2.2). On the web it compiles over
// the SDL2 shim (platform/SDL2Types.h), which implements the subset of sf:: used here
// (option A, §4). Only src/backend/sfml/ and src/platform/ may name sf:: (lint backend-leak);
// only render/DeviceFactory.cpp includes this header.

#include "Common.h"
#include "render/RenderDevice.h"

#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace mcrf::render {

class SfmlDevice final : public RenderDevice {
public:
    // `backbuffer` yields the window, or the headless texture (created on first use, #451).
    explicit SfmlDevice(std::function<sf::RenderTarget&()> backbuffer);
    ~SfmlDevice() override;

    const Caps& caps() const override;

    TextureHandle createTexture(const TextureDesc&) override;
    void destroyTexture(TextureHandle) override;
    mcrf::Vector2u textureSize(TextureHandle) const override;
    void upload(TextureHandle, mcrf::IntRect region, const std::uint8_t* rgba,
                std::size_t row_bytes) override;
    Image read(TextureHandle, mcrf::IntRect region) override;
    Image readBackbuffer() override;

    ShaderHandle createShader(std::string_view fragment_source) override;
    void destroyShader(ShaderHandle) override;

    void submit(const Frame&) override;
    mcrf::Vector2u backbufferSize() const override;
    void present() override;

    unsigned nativeTexture(TextureHandle) override;
    void runNative(const std::function<void()>& gl_work) override;

    void drawLegacy(sf::RenderTarget& target, const DrawCmd& cmd, const Vertex* vertices,
                    const Uniform* uniforms) override;
    void drawLegacyDrawable(sf::RenderTarget& target, const sf::Drawable& drawable,
                            const Affine2D& transform, Blend blend, const sf::Shader* shader) override;
    void runNativeLegacy(sf::RenderTarget& target, const std::function<void()>& gl_work) override;
    sf::RenderTexture& legacyRenderTexture(TextureHandle) override;
    const sf::Texture& legacyTexture(TextureHandle) override;
    Image readLegacy(sf::RenderTarget& target) override;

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
    sf::Shader& shader(ShaderHandle, const char* what);
    void drawOn(sf::RenderTarget& target, const DrawCmd& cmd, const Vertex* vertices,
                const Uniform* uniforms);

    std::function<sf::RenderTarget&()> backbuffer_;
    mutable std::once_flag caps_once_;   // caps() may be first called off the device thread
    mutable std::unique_ptr<Caps> caps_;
    std::unordered_map<std::uint32_t, TextureSlot> textures_;
    std::unordered_map<std::uint32_t, std::unique_ptr<sf::Shader>> shaders_;
    std::vector<Vertex> turned_;   // drawOn's scratch: vertices of a BottomLeft texture's draw
    std::uint32_t next_texture_ = 1, next_shader_ = 1;
};

} // namespace mcrf::render
