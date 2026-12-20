#pragma once
// #755: backend #1, RenderDevice over SFML 2.6 (plan-755 §2.2). On the web it compiles over
// the SDL2 shim (platform/SDL2Types.h), which implements the subset of sf:: used here
// (option A, §4). Only src/backend/sfml/ and src/platform/ may name sf:: (lint backend-leak);
// only render/DeviceFactory.cpp includes this header.

#include "Common.h"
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
    // The backbuffer is `window`, or (window null, --headless) an offscreen render texture of
    // `headless_size`, created when a pass first draws into it (#451: the engine checks for a
    // display before it renders).
    SfmlDevice(sf::RenderWindow* window, mcrf::Vector2u headless_size);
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

    void beginPassImmediate(TextureHandle target, const std::optional<mcrf::Color>& clear,
                            const View& view) override;
    void setViewImmediate(TextureHandle target, const View& view) override;
    void endPassImmediate(TextureHandle target) override;
    void drawImmediate(TextureHandle target, const DrawCmd& cmd, const Vertex* vertices,
                       const Uniform* uniforms) override;
    void runNativeImmediate(TextureHandle target, const std::function<void()>& gl_work) override;

    sf::RenderTarget& legacyTarget(TextureHandle target) override;
    void drawLegacyDrawable(TextureHandle target, const sf::Drawable& drawable,
                            const Affine2D& transform, Blend blend) override;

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
    // The window, or the headless render texture (created here on first use).
    sf::RenderTarget& backbuffer();
    // The backend target a handle names: the backbuffer for null, else a render target's
    // texture (DeviceError for a plain texture or an unknown handle).
    sf::RenderTarget& targetOf(TextureHandle h, const char* what);

    sf::RenderWindow* window_ = nullptr;
    mcrf::Vector2u headless_size_;
    std::unique_ptr<sf::RenderTexture> headless_;
    mutable std::once_flag caps_once_;   // caps() may be first called off the device thread
    mutable std::unique_ptr<Caps> caps_;
    std::unordered_map<std::uint32_t, TextureSlot> textures_;
    std::unordered_map<std::uint32_t, ShaderSlot> shaders_;
    std::vector<Vertex> turned_;   // drawOn's scratch: vertices of a BottomLeft texture's draw
    std::uint32_t next_texture_ = 1, next_shader_ = 1;
};

} // namespace mcrf::render
