#include "backend/sfml/SfmlDevice.h"
#include "render/Texture.h"   // assertDeviceThread
#include "render/RenderContext.h"   // RenderContext::assertNotRecorded, assertNoRecordedWrite
#include "render/DeviceFactory.h"
#include "render/ShaderDialect.h"
#include "backend/sfml/SfmlWindow.h"   // the sf::RenderWindow behind a platform::Window
#include "platform/GLContext.h"        // gl::initGL in runNative (#731)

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

// #562/#563: a cache texture is painted with kCachePaintBlend (the stored colour is
// premultiplied; stored alpha accumulates as a + (1-a)*dst_a), then composited with
// kPremultipliedBlend so alpha is not applied twice. Blend::CachePaint and
// Blend::Premultiplied name them; nothing outside this backend spells them (#755 S4).
const sf::BlendMode kCachePaintBlend(
    sf::BlendMode::SrcAlpha, sf::BlendMode::OneMinusSrcAlpha, sf::BlendMode::Add,
    sf::BlendMode::One, sf::BlendMode::OneMinusSrcAlpha, sf::BlendMode::Add);
const sf::BlendMode kPremultipliedBlend(
    sf::BlendMode::One, sf::BlendMode::OneMinusSrcAlpha, sf::BlendMode::Add);

const sf::BlendMode& blendMode(Blend b) {
    switch (b) {
        case Blend::Alpha:         return sf::BlendAlpha;
        case Blend::Add:           return sf::BlendAdd;
        case Blend::CachePaint:    return kCachePaintBlend;
        case Blend::Premultiplied: return kPremultipliedBlend;
    }
    throw DeviceError("SfmlDevice: unknown blend state");
}

// #731: the engine shader dialect (render/ShaderDialect.h) as this device compiles it. The
// prologue declares mcrf_texture, mcrf_uv, mcrf_color and mcrf_out, then a #line directive
// that numbers the user's first line 1, so the info log's lines are the user's
// (tests/unit/shader_dialect_test.py).
#ifdef MCRF_SDL2
// The web shim: GLSL ES 1.00, its fixed vertex stage's varyings and sampler (SDL2Renderer).
// Deleted with the shim.
const char* const kShaderPrologue =
    "precision mediump float;\n"
    "uniform sampler2D u_texture;\n"
    "varying vec2 v_texcoord;\n"
    "varying vec4 v_color;\n"
    "#define texture texture2D\n"
    "#define mcrf_texture u_texture\n"
    "#define mcrf_uv v_texcoord\n"
    "#define mcrf_color v_color\n"
    "#define mcrf_out gl_FragColor\n"
    "#line 1\n";
#else
// Desktop SFML: GLSL 1.30 on the compatibility context, which has in/out/texture() and still
// has the fixed-function inputs SFML's vertex stage writes (gl_TexCoord[0], gl_Color).
// mcrf_uv is gl_TexCoord[0].xy as before, so a ported shader's pixels are unchanged (Q6).
const char* const kShaderPrologue =
    "#version 130\n"
    "uniform sampler2D mcrf_texture;\n"
    "#define mcrf_uv (gl_TexCoord[0].xy)\n"
    "#define mcrf_color gl_Color\n"
    "out vec4 mcrf_out;\n"
    "#line 0\n";   // GLSL 1.30: the line after `#line N` is N + 1 (3.30 changed it to N)
#endif

sf::Transform toSf(const Affine2D& t) {
    return sf::Transform(t.a, t.b, t.tx,
                         t.c, t.d, t.ty,
                         0.f, 0.f, 1.f);
}

Image toImage(const sf::Image& img, mcrf::IntRect region) {
    const mcrf::Vector2u size = fromSf(img.getSize());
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


// An engine View as an SFML one for a target of `size`: the world rectangle, and the pixel
// viewport as the fraction SFML stores (which SFML's getViewport rounds back to these pixels).
sf::View toSfView(const View& v, mcrf::Vector2u size) {
    sf::View view(toSf(v.world));
    view.setViewport(sf::FloatRect(
        float(v.viewport_px.left) / size.x, float(v.viewport_px.top) / size.y,
        float(v.viewport_px.width) / size.x, float(v.viewport_px.height) / size.y));
    return view;
}

} // namespace

SfmlDevice::SfmlDevice() = default;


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
        c->shader_dialect = kShaderDialect;      // #731: the engine dialect (kShaderPrologue)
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
    s.origin = desc.origin;
    if (desc.render_target && desc.origin != Origin::TopLeft)
        throw DeviceError("SfmlDevice: a render target is drawn by the device, with a top-left origin");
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
    return fromSf(slot(h, "textureSize").sampled().getSize());
}

void SfmlDevice::upload(TextureHandle h, mcrf::IntRect region, const std::uint8_t* rgba,
                        std::size_t row_bytes) {
    assertDeviceThread("upload");
    RenderContext::assertNotRecorded(h, "SfmlDevice::upload");   // #755 S8
    TextureSlot& s = slot(h, "upload");
    if (s.target) throw DeviceError("SfmlDevice::upload: a render target is drawn into, not uploaded to");
    if (s.origin != Origin::TopLeft)
        throw DeviceError("SfmlDevice::upload: a BottomLeft texture is written by native rendering only");
    const mcrf::Vector2u size = fromSf(s.texture->getSize());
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
    RenderContext::assertNoRecordedWrite(h, "SfmlDevice::read");   // #755 S8
    const TextureSlot& s = slot(h, "read");
    const sf::Image img = s.sampled().copyToImage();
    if (s.origin == Origin::TopLeft) return toImage(img, region);
    // BottomLeft: the rows come back top to bottom, as read() promises.
    Image all = toImage(img, whole(fromSf(img.getSize())));
    const mcrf::Vector2u size = all.size();
    const std::size_t row = std::size_t(size.x) * 4;
    std::vector<std::uint8_t> tmp(row);
    for (unsigned y = 0; y < size.y / 2; ++y) {
        std::uint8_t* a = all.pixels() + row * y;
        std::uint8_t* b = all.pixels() + row * (size.y - 1 - y);
        std::memcpy(tmp.data(), a, row); std::memcpy(a, b, row); std::memcpy(b, tmp.data(), row);
    }
    if (region.left < 0 || region.top < 0 || region.width < 0 || region.height < 0 ||
        unsigned(region.left + region.width) > size.x || unsigned(region.top + region.height) > size.y)
        throw DeviceError("SfmlDevice: read region outside the texture");
    Image out(mcrf::Vector2u(unsigned(region.width), unsigned(region.height)), mcrf::Color::Transparent);
    for (int y = 0; y < region.height; ++y)
        std::memcpy(out.pixels() + std::size_t(y) * region.width * 4,
                    all.pixels() + (std::size_t(region.top + y) * size.x + region.left) * 4,
                    std::size_t(region.width) * 4);
    return out;
}

Image SfmlDevice::readBackbuffer(SurfaceId surf) {
    assertDeviceThread("readBackbuffer");
    RenderContext::assertNoRecordedWrite(surf, "SfmlDevice::readBackbuffer");   // #755 S8
    sf::RenderTarget& bb = backbuffer(surf, "readBackbuffer");
    if (auto* rt = dynamic_cast<sf::RenderTexture*>(&bb)) {
        rt->display();   // what has been drawn so far
        const sf::Image img = rt->getTexture().copyToImage();
        return toImage(img, whole(fromSf(img.getSize())));
    }
    auto* win = dynamic_cast<sf::RenderWindow*>(&bb);
    if (!win) throw DeviceError("SfmlDevice::readBackbuffer: the backbuffer is neither a window nor a texture");
#if defined(MCRF_SDL2)
    // The web shim cannot copy the window into a texture (#755 S12: its Texture::update(window)
    // was an empty stub that returned a blank image). Nothing reads the web window back: a
    // windowed screenshot draws into an offscreen target (GameEngine::captureOnDeviceThread).
    throw DeviceError("SfmlDevice::readBackbuffer: the web build cannot read the window back");
#else
    sf::Texture tex;
    if (!tex.create(win->getSize().x, win->getSize().y))
        throw DeviceError("SfmlDevice::readBackbuffer: could not create the readback texture");
    tex.update(*win);
    const sf::Image img = tex.copyToImage();
    return toImage(img, whole(fromSf(img.getSize())));
#endif
}

// ---- Surfaces (#731 B6) ---------------------------------------------------------------------

SurfaceId SfmlDevice::createSurface(platform::Window* window, mcrf::Vector2u offscreen_size) {
    assertDeviceThread("createSurface");
    SurfaceSlot s;
    if (window) {
        for (const auto& [id, other] : surfaces_)
            if (other.window)
                throw DeviceError("SfmlDevice: the SFML backend presents on one window; a second "
                                  "window is the SDL3 backend's (#732)");
        s.window = &platform::sfml::renderWindowOf(*window);
    } else {
        if (offscreen_size.x == 0 || offscreen_size.y == 0)
            throw DeviceError("SfmlDevice: an offscreen surface needs a non-zero size");
        s.size = offscreen_size;
    }
    const SurfaceId id{next_surface_++};
    surfaces_.emplace(id.id, std::move(s));
    return id;
}

void SfmlDevice::destroySurface(SurfaceId id) {
    assertDeviceThread("destroySurface");
    if (surfaces_.erase(id.id) == 0)
        throw DeviceError("SfmlDevice::destroySurface: no surface has id " + std::to_string(id.id));
}

const SfmlDevice::SurfaceSlot& SfmlDevice::surface(SurfaceId id, const char* what) const {
    auto it = surfaces_.find(id.id);
    if (it == surfaces_.end())
        throw DeviceError(std::string("SfmlDevice::") + what + ": no surface has id " + std::to_string(id.id));
    return it->second;
}

sf::RenderTarget& SfmlDevice::backbuffer(SurfaceId id, const char* what) {
    SurfaceSlot& s = surface(id, what);
    if (s.window) return *s.window;
    if (!s.offscreen) {
        auto rt = std::make_unique<sf::RenderTexture>();
        if (!rt->create(s.size.x, s.size.y))
            throw DeviceError("SfmlDevice: could not create the " + std::to_string(s.size.x) + "x" +
                              std::to_string(s.size.y) + " offscreen backbuffer");
        s.offscreen = std::move(rt);
    }
    return *s.offscreen;
}

sf::RenderTarget& SfmlDevice::targetOf(SurfaceId surf, TextureHandle h, const char* what) {
    if (!h) return backbuffer(surf, what);
    TextureSlot& s = slot(h, what);
    if (!s.target)
        throw DeviceError(std::string("SfmlDevice::") + what + ": texture " + std::to_string(h.id) +
                          " is not a render target");
    return *s.target;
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
    std::string source(kShaderPrologue);
    source.append(fragment_source);
    const bool ok = sh->loadFromMemory(source, sf::Shader::Fragment);
    sf::err().rdbuf(old);
    if (!ok) {
        std::string msg = log.str();
        throw ShaderError(msg.empty() ? "Shader compilation failed (unknown error)" : msg);
    }
    const ShaderHandle h{next_shader_++};
    ShaderSlot slot;
    slot.program = std::move(sh);
    shaders_.emplace(h.id, std::move(slot));
    return h;
}

void SfmlDevice::destroyShader(ShaderHandle h) {
    assertDeviceThread("destroyShader");
    if (shaders_.erase(h.id) == 0)
        throw DeviceError("SfmlDevice::destroyShader: no shader has id " + std::to_string(h.id));
}

SfmlDevice::ShaderSlot& SfmlDevice::shader(ShaderHandle h, const char* what) {
    auto it = shaders_.find(h.id);
    if (it == shaders_.end())
        throw DeviceError(std::string("SfmlDevice::") + what + ": no shader has id " + std::to_string(h.id));
    return it->second;
}

const std::string& SfmlDevice::ShaderSlot::name(std::uint32_t id) {
    auto it = names.find(id);
    if (it != names.end()) return it->second;
    return names.emplace(id, uniformName(id)).first->second;   // uniformName throws for an unknown id
}

// ---- Drawing ------------------------------------------------------------------------------

void SfmlDevice::drawOn(sf::RenderTarget& target, const DrawCmd& cmd, const Vertex* vertices,
                        const Uniform* uniforms) {
    sf::RenderStates states;
    states.transform = toSf(cmd.transform);
    states.blendMode = blendMode(cmd.pipeline.blend);
    states.texture = nullptr;
    if (cmd.texture) {
        const TextureSlot& tex = slot(cmd.texture, "draw");
        states.texture = &tex.sampled();
        if (tex.origin == Origin::BottomLeft) {
            // The texture-origin rule: engine coordinates are top-left, the rows bottom-up, so
            // v turns about the texture's height (as a negative-height sprite rect did, #612).
            const float h = static_cast<float>(tex.sampled().getSize().y);
            turned_.assign(vertices, vertices + cmd.vertex_count);
            for (Vertex& v : turned_) v.uv.y = h - v.uv.y;
            vertices = turned_.data();
        }
    }
    if (cmd.pipeline.shader) {
        ShaderSlot& slot = shader(cmd.pipeline.shader, "draw");
        sf::Shader& sh = *slot.program;
        // The draw's texture is the dialect's sampler, mcrf_texture (the web shim binds
        // u_texture, which its prologue names mcrf_texture, at the draw and ignores this).
        sh.setUniform("mcrf_texture", sf::Shader::CurrentTexture);
        // The draw's snapshot, in order (a later value of a name wins), applied at this draw.
        // A name the snapshot leaves out keeps the program's last value (GL keeps uniform
        // values in the program object), as it did when drawables set them on a shared
        // sf::Shader.
        for (std::uint32_t i = 0; i < cmd.uniforms.count; ++i) {
            const Uniform& u = uniforms[i];
            const std::string& name = slot.name(u.name);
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
    const sf::Vertex* v = reinterpret_cast<const sf::Vertex*>(vertices);
    // One quad given as the two triangles of a 4-vertex strip (s0 s1 s2, s2 s1 s3: what
    // geom::stripToList makes of a sprite's strip, RenderContext::drawSmallStrip) goes back to
    // SFML as that strip. SFML draws 4 vertices or fewer through its vertex cache (transformed
    // on the CPU, no client-array setup), which is how sf::Sprite drew and much cheaper per
    // draw than 6 vertices; the triangles, and so the pixels, are the same.
    if (!cmd.as_list && cmd.vertex_count == 6 && std::memcmp(&v[3], &v[2], sizeof(sf::Vertex)) == 0 &&
        std::memcmp(&v[4], &v[1], sizeof(sf::Vertex)) == 0) {
        const sf::Vertex strip[4] = {v[0], v[1], v[2], v[5]};
        target.draw(strip, 4, sf::TriangleStrip, states);
        return;
    }
    target.draw(v, cmd.vertex_count, sf::Triangles, states);
}

// ---- Frames ------------------------------------------------------------------------------

void SfmlDevice::submit(const Frame& frame) {
    assertDeviceThread("submit");
    for (const Pass& pass : frame.passes) {
        if (std::size_t(pass.first_cmd) + pass.cmd_count > frame.cmds.size())
            throw DeviceError("SfmlDevice::submit: a pass names commands outside the frame");
        sf::RenderTarget& t = targetOf(frame.surface, pass.target, "submit");
        auto* rt = pass.target ? dynamic_cast<sf::RenderTexture*>(&t) : nullptr;
        // Clear first, then the view: on the web shim clear() is what binds a render texture's
        // framebuffer and resets its view; a pass that keeps the contents binds without clearing.
        if (pass.clear) {
            t.clear(toSf(*pass.clear));
        }
#if defined(MCRF_SDL2)
        else if (rt) {
            rt->bindForDrawing();
        }
#endif
        t.setView(toSfView(pass.view, fromSf(t.getSize())));
        for (std::uint32_t i = 0; i < pass.cmd_count; ++i) {
            const DrawCmd& cmd = frame.cmds[pass.first_cmd + i];
            if (std::size_t(cmd.first_vertex) + cmd.vertex_count > frame.vertices.size() ||
                std::size_t(cmd.uniforms.first) + cmd.uniforms.count > frame.uniforms.size())
                throw DeviceError("SfmlDevice::submit: a command names data outside the frame");
            drawOn(t, cmd, frame.vertices.data() + cmd.first_vertex,
                   frame.uniforms.data() + cmd.uniforms.first);
        }
        // What was drawn becomes what sampling the target reads (the web shim also unbinds
        // its framebuffer here, balancing the bind above).
        if (rt) rt->display();
    }
}

// Never creates the offscreen backbuffer: a size query needs no display (#451).
mcrf::Vector2u SfmlDevice::backbufferSize(SurfaceId id) const {
    const SurfaceSlot& s = surface(id, "backbufferSize");
    return s.window ? fromSf(s.window->getSize()) : s.size;
}

void SfmlDevice::acquireBackbuffer(SurfaceId id) {
    assertDeviceThread("acquireBackbuffer");
    (void)backbuffer(id, "acquireBackbuffer");   // throws DeviceError when the offscreen one cannot be made
}

void SfmlDevice::present(SurfaceId id) {
    assertDeviceThread("present");
    SurfaceSlot& s = surface(id, "present");
    if (s.window) { s.window->display(); return; }
    if (s.offscreen) s.offscreen->display();   // an offscreen surface nothing drew on has none
}

// ---- The composite slot -------------------------------------------------------------------

unsigned SfmlDevice::nativeTexture(TextureHandle h) {
    assertDeviceThread("nativeTexture");
    return slot(h, "nativeTexture").sampled().getNativeHandle();
}

void SfmlDevice::runNative(SurfaceId surf, TextureHandle h, const std::function<void()>& gl_work) {
    assertDeviceThread("runNative");
    sf::RenderTarget& target = targetOf(surf, h, "runNative");
#if defined(MCRF_SDL2)
    // The shim keeps no GL state cache of its own: there is nothing to save or reset.
    (void)target;
    gl::initGL();   // #731: this backend made the context (the shim's window); a no-op after the first
    gl_work();
#else
    target.pushGLStates();
    try {
        // #731: SFML made the context, and pushGLStates made the target's current: load the
        // GL functions the 3D code uses on it (a no-op after the first success). The work
        // asks gl::isGLReady() and reports a failure itself.
        gl::initGL();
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

namespace mcrf::render {

// render/DeviceFactory.h: what this backend provides (as platform/Platform.h's createWindow()).
// Desktop: SFML. Web: the same backend over the SDL2 shim (plan-755 §4, option A).
std::unique_ptr<RenderDevice> createDevice() {
    return std::make_unique<SfmlDevice>();
}

} // namespace mcrf::render
