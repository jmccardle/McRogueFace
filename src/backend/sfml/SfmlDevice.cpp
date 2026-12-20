#include "backend/sfml/SfmlDevice.h"
#include "render/Texture.h"   // assertDeviceThread

#include <cstddef>
#include <cstring>
#include <sstream>
#include <string>

namespace mcrf::render {

// render::Vertex is passed to SFML as sf::Vertex without conversion.
static_assert(sizeof(Vertex) == sizeof(sf::Vertex), "render::Vertex must match sf::Vertex");
static_assert(offsetof(Vertex, pos) == offsetof(sf::Vertex, position), "render::Vertex::pos");
static_assert(offsetof(Vertex, color) == offsetof(sf::Vertex, color), "render::Vertex::color");
static_assert(offsetof(Vertex, uv) == offsetof(sf::Vertex, texCoords), "render::Vertex::uv");

namespace {

const sf::BlendMode& blendMode(Blend b) {
    switch (b) {
        case Blend::Alpha:         return sf::BlendAlpha;
        case Blend::Add:           return sf::BlendAdd;
        case Blend::CachePaint:    return kCachePaintBlend;
        case Blend::Premultiplied: return kPremultipliedBlend;
    }
    throw DeviceError("SfmlDevice: unknown blend state");
}

sf::Transform toSf(const Affine2D& t) {
    return sf::Transform(t.a, t.b, t.tx,
                         t.c, t.d, t.ty,
                         0.f, 0.f, 1.f);
}

Image toImage(const sf::Image& img, mcrf::IntRect region) {
    const mcrf::Vector2u size = img.getSize();
    if (region.left < 0 || region.top < 0 || region.width < 0 || region.height < 0 ||
        unsigned(region.left + region.width) > size.x || unsigned(region.top + region.height) > size.y)
        throw DeviceError("SfmlDevice: read region outside the texture");
    if (region.left == 0 && region.top == 0 && unsigned(region.width) == size.x &&
        unsigned(region.height) == size.y)   // (the web shim's IntRect has no operator==)
        return Image(size, img.getPixelsPtr());
    Image out(mcrf::Vector2u(unsigned(region.width), unsigned(region.height)), mcrf::Color::Transparent);
    const std::uint8_t* src = img.getPixelsPtr();
    for (int y = 0; y < region.height; ++y)
        std::memcpy(out.pixels() + std::size_t(y) * region.width * 4,
                    src + (std::size_t(region.top + y) * size.x + region.left) * 4,
                    std::size_t(region.width) * 4);
    return out;
}

mcrf::IntRect whole(mcrf::Vector2u size) { return mcrf::IntRect(0, 0, int(size.x), int(size.y)); }

} // namespace

SfmlDevice::SfmlDevice(std::function<sf::RenderTarget&()> backbuffer)
    : backbuffer_(std::move(backbuffer)) {}

SfmlDevice::~SfmlDevice() = default;

const Caps& SfmlDevice::caps() const {
    std::call_once(caps_once_, [this] {
        auto c = std::make_unique<Caps>();
        c->rasterizer = true;
        c->render_targets = true;
        c->readback = true;
        c->shaders = sf::Shader::isAvailable();
        c->native_gl = true;
        c->max_texture_size = sf::Texture::getMaximumSize();
#ifdef MCRF_SDL2
        c->shader_dialect = "glsl-es100-mcrf";   // u_texture / v_texcoord / v_color
#else
        c->shader_dialect = "glsl120-sfml";      // gl_TexCoord[0], gl_Color, uniform sampler2D texture
#endif
        caps_ = std::move(c);
    });
    return *caps_;
}

// ---- Textures -----------------------------------------------------------------------------

TextureHandle SfmlDevice::createTexture(const TextureDesc& desc) {
    assertDeviceThread("createTexture");
    if (desc.size.x == 0 || desc.size.y == 0)
        throw DeviceError("SfmlDevice: a texture needs a non-zero size");
    TextureSlot s;
    if (desc.render_target) {
        s.target = std::make_unique<sf::RenderTexture>();
        if (!s.target->create(desc.size.x, desc.size.y))
            throw DeviceError("SfmlDevice: could not create a " + std::to_string(desc.size.x) + "x" +
                              std::to_string(desc.size.y) + " render target");
        s.target->setSmooth(desc.filter == Filter::Linear);
    } else {
        s.texture = std::make_unique<sf::Texture>();
        if (!s.texture->create(desc.size.x, desc.size.y))
            throw DeviceError("SfmlDevice: could not create a " + std::to_string(desc.size.x) + "x" +
                              std::to_string(desc.size.y) + " texture");
        s.texture->setSmooth(desc.filter == Filter::Linear);
    }
    const TextureHandle h{next_texture_++};
    textures_.emplace(h.id, std::move(s));
    return h;
}

void SfmlDevice::destroyTexture(TextureHandle h) {
    assertDeviceThread("destroyTexture");
    if (textures_.erase(h.id) == 0)
        throw DeviceError("SfmlDevice::destroyTexture: no texture has id " + std::to_string(h.id));
}

const SfmlDevice::TextureSlot& SfmlDevice::slot(TextureHandle h, const char* what) const {
    auto it = textures_.find(h.id);
    if (it == textures_.end())
        throw DeviceError(std::string("SfmlDevice::") + what + ": no texture has id " + std::to_string(h.id));
    return it->second;
}

mcrf::Vector2u SfmlDevice::textureSize(TextureHandle h) const {
    assertDeviceThread("textureSize");
    return slot(h, "textureSize").sampled().getSize();
}

void SfmlDevice::upload(TextureHandle h, mcrf::IntRect region, const std::uint8_t* rgba,
                        std::size_t row_bytes) {
    assertDeviceThread("upload");
    TextureSlot& s = slot(h, "upload");
    if (s.target) throw DeviceError("SfmlDevice::upload: a render target is drawn into, not uploaded to");
    const mcrf::Vector2u size = s.texture->getSize();
    if (region.left < 0 || region.top < 0 || region.width <= 0 || region.height <= 0 ||
        unsigned(region.left + region.width) > size.x || unsigned(region.top + region.height) > size.y)
        throw DeviceError("SfmlDevice::upload: region outside the texture");
    const std::size_t packed = std::size_t(region.width) * 4;
    if (row_bytes < packed) throw DeviceError("SfmlDevice::upload: row_bytes shorter than a row");
    if (row_bytes == packed) {
        s.texture->update(rgba, unsigned(region.width), unsigned(region.height),
                          unsigned(region.left), unsigned(region.top));
        return;
    }
    std::vector<std::uint8_t> rows(packed * region.height);
    for (int y = 0; y < region.height; ++y)
        std::memcpy(rows.data() + packed * y, rgba + row_bytes * y, packed);
    s.texture->update(rows.data(), unsigned(region.width), unsigned(region.height),
                      unsigned(region.left), unsigned(region.top));
}

Image SfmlDevice::read(TextureHandle h, mcrf::IntRect region) {
    assertDeviceThread("read");
    return toImage(slot(h, "read").sampled().copyToImage(), region);
}

Image SfmlDevice::readBackbuffer() {
    assertDeviceThread("readBackbuffer");
    return readLegacy(backbuffer_());
}

Image SfmlDevice::readLegacy(sf::RenderTarget& target) {
    if (auto* rt = dynamic_cast<sf::RenderTexture*>(&target)) {
        rt->display();   // what has been drawn so far
        const sf::Image img = rt->getTexture().copyToImage();
        return toImage(img, whole(img.getSize()));
    }
    if (auto* win = dynamic_cast<sf::RenderWindow*>(&target)) {
        sf::Texture tex;
        if (!tex.create(win->getSize().x, win->getSize().y))
            throw DeviceError("SfmlDevice::readLegacy: could not create the readback texture");
        tex.update(*win);
        const sf::Image img = tex.copyToImage();
        return toImage(img, whole(img.getSize()));
    }
    throw DeviceError("SfmlDevice::readLegacy: the target is neither a window nor a texture");
}

const sf::Texture& SfmlDevice::legacyTexture(TextureHandle h) {
    return slot(h, "legacyTexture").sampled();
}

// ---- Shaders ------------------------------------------------------------------------------

ShaderHandle SfmlDevice::createShader(std::string_view fragment_source) {
    assertDeviceThread("createShader");
    if (!caps().shaders)
        throw DeviceError("Shaders are not available on this system (no GPU support or OpenGL too old)");
    auto sh = std::make_unique<sf::Shader>();
    std::streambuf* old = sf::err().rdbuf();   // SFML reports the info log on sf::err()
    std::ostringstream log;
    sf::err().rdbuf(log.rdbuf());
    const bool ok = sh->loadFromMemory(std::string(fragment_source), sf::Shader::Fragment);
    sf::err().rdbuf(old);
    if (!ok) {
        std::string msg = log.str();
        throw ShaderError(msg.empty() ? "Shader compilation failed (unknown error)" : msg);
    }
    const ShaderHandle h{next_shader_++};
    shaders_.emplace(h.id, std::move(sh));
    return h;
}

void SfmlDevice::destroyShader(ShaderHandle h) {
    assertDeviceThread("destroyShader");
    if (shaders_.erase(h.id) == 0)
        throw DeviceError("SfmlDevice::destroyShader: no shader has id " + std::to_string(h.id));
}

sf::Shader& SfmlDevice::shader(ShaderHandle h, const char* what) {
    auto it = shaders_.find(h.id);
    if (it == shaders_.end())
        throw DeviceError(std::string("SfmlDevice::") + what + ": no shader has id " + std::to_string(h.id));
    return *it->second;
}

// ---- Drawing ------------------------------------------------------------------------------

void SfmlDevice::drawOn(sf::RenderTarget& target, const DrawCmd& cmd, const Vertex* vertices,
                        const Uniform* uniforms) {
    sf::RenderStates states;
    states.transform = toSf(cmd.transform);
    states.blendMode = blendMode(cmd.pipeline.blend);
    states.texture = cmd.texture ? &slot(cmd.texture, "draw").sampled() : nullptr;
    if (cmd.pipeline.shader) {
        sf::Shader& sh = shader(cmd.pipeline.shader, "draw");
        // The SFML dialect samples the draw's texture through `uniform sampler2D texture`.
        sh.setUniform("texture", sf::Shader::CurrentTexture);
        for (std::uint32_t i = 0; i < cmd.uniforms.count; ++i) {
            const Uniform& u = uniforms[i];
            const std::string& name = uniformName(u.name);
            switch (u.count) {
                case 1: sh.setUniform(name, u.v[0]); break;
                case 2: sh.setUniform(name, sf::Glsl::Vec2(u.v[0], u.v[1])); break;
                case 3: sh.setUniform(name, sf::Glsl::Vec3(u.v[0], u.v[1], u.v[2])); break;
                case 4: sh.setUniform(name, sf::Glsl::Vec4(u.v[0], u.v[1], u.v[2], u.v[3])); break;
                default: throw DeviceError("SfmlDevice: uniform '" + name + "' has " +
                                           std::to_string(u.count) + " components (1-4)");
            }
        }
        states.shader = &sh;
    } else if (cmd.uniforms.count) {
        throw DeviceError("SfmlDevice: uniforms given to a draw without a shader");
    }
    target.draw(reinterpret_cast<const sf::Vertex*>(vertices), cmd.vertex_count, sf::Triangles, states);
}

void SfmlDevice::drawLegacy(sf::RenderTarget& target, const DrawCmd& cmd, const Vertex* vertices,
                            const Uniform* uniforms) {
    drawOn(target, cmd, vertices, uniforms);
}

void SfmlDevice::submit(const Frame& frame) {
    assertDeviceThread("submit");
    for (const Pass& pass : frame.passes) {
        sf::RenderTexture* rt = nullptr;
        if (pass.target) {
            rt = slot(pass.target, "submit").target.get();
            if (!rt) throw DeviceError("SfmlDevice::submit: a pass targets a texture that is not a render target");
        }
        sf::RenderTarget& t = rt ? static_cast<sf::RenderTarget&>(*rt) : backbuffer_();
        if (std::size_t(pass.first_cmd) + pass.cmd_count > frame.cmds.size())
            throw DeviceError("SfmlDevice::submit: a pass names commands outside the frame");

        const sf::View saved = t.getView();
        const mcrf::Vector2u size = t.getSize();
        sf::View view(pass.view.world);
        view.setViewport(mcrf::FloatRect(
            float(pass.view.viewport_px.left) / size.x, float(pass.view.viewport_px.top) / size.y,
            float(pass.view.viewport_px.width) / size.x, float(pass.view.viewport_px.height) / size.y));
        t.setView(view);
        if (pass.clear) t.clear(*pass.clear);
        for (std::uint32_t i = 0; i < pass.cmd_count; ++i) {
            const DrawCmd& cmd = frame.cmds[pass.first_cmd + i];
            if (std::size_t(cmd.first_vertex) + cmd.vertex_count > frame.vertices.size() ||
                std::size_t(cmd.uniforms.first) + cmd.uniforms.count > frame.uniforms.size())
                throw DeviceError("SfmlDevice::submit: a command names data outside the frame");
            drawOn(t, cmd, frame.vertices.data() + cmd.first_vertex,
                   frame.uniforms.data() + cmd.uniforms.first);
        }
        t.setView(saved);
        if (rt) rt->display();
    }
}

mcrf::Vector2u SfmlDevice::backbufferSize() const { return backbuffer_().getSize(); }

void SfmlDevice::present() {
    assertDeviceThread("present");
    sf::RenderTarget& bb = backbuffer_();
    if (auto* win = dynamic_cast<sf::RenderWindow*>(&bb)) { win->display(); return; }
    if (auto* rt = dynamic_cast<sf::RenderTexture*>(&bb)) { rt->display(); return; }
    throw DeviceError("SfmlDevice::present: the backbuffer is neither a window nor a texture");
}

// ---- The composite slot -------------------------------------------------------------------

// Not checked for the device thread: a name lookup, made inside 3D work that runs on whichever
// thread renders a legacy target (a screenshot from the API server's capture thread, #585).
unsigned SfmlDevice::nativeTexture(TextureHandle h) {
    return slot(h, "nativeTexture").sampled().getNativeHandle();
}

void SfmlDevice::runNative(const std::function<void()>& gl_work) {
    assertDeviceThread("runNative");
    runNativeLegacy(backbuffer_(), gl_work);
}

void SfmlDevice::runNativeLegacy(sf::RenderTarget& target, const std::function<void()>& gl_work) {
#if defined(MCRF_SDL2)
    // The shim keeps no GL state cache of its own: there is nothing to save or reset.
    (void)target;
    gl_work();
#else
    target.pushGLStates();
    try {
        gl_work();
    } catch (...) {
        target.popGLStates();
        target.resetGLStates();
        throw;
    }
    target.popGLStates();
    // #583: popGLStates restores the real client-array state but not SFML's cache of it.
    target.resetGLStates();
#endif
}

} // namespace mcrf::render
