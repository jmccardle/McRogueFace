// Sdl3Device.cpp -- the SDL3 backend's render device: RenderDevice over OpenGL 3.3 core or
// OpenGL ES 3.0 (#731, plan section 4). It defines render::createDevice()
// (render/DeviceFactory.h) for this build.
//
// The pixels are those SFML 2.6 draws through the fixed-function pipeline (the engine's
// renderer through 0.6); Mesa runs fixed function as generated shaders, so this device writes
// the same arithmetic out explicitly (plan 4.3):
//   1. Projection and viewport as sf::RenderTarget::applyCurrentView: the view's matrix as
//      sf::View::getTransform builds it, glViewport(left, height - (top + h), w, h), the same
//      for the backbuffer and for render targets, which are therefore stored bottom-up.
//   2. Positions: draws SFML sent through its vertex cache (4 vertices or fewer) are
//      transformed on the CPU (sf::Transform::transformPoint) under an identity model-view;
//      the others by the model-view-projection product as Mesa forms it on the CPU
//      (_math_matrix_mul_matrix, projection times model-view). The vertex shader takes the
//      dot product of each row with (x, y, 0, 1), as fixed function does.
//   3. Texture coordinates are texels, through SFML's texture matrix (sf::Texture::bind,
//      Pixels): rows (1/w, 0, 0, 0) and (0, 1/h, 0, 0), or (0, -1/h, 0, 1) for a render
//      target (bottom-up). A BottomLeft plain texture has its v turned on the CPU first
//      (h - v), so it samples as a texture SFML loaded top-down would.
//   4. A 6-vertex quad that is the two triangles of a 4-vertex strip is drawn as that strip
//      (what SFML 2.6 draws for a quad), everything else as a triangle list, vertices in order.
//   5. Fragment: texel times colour (GL_MODULATE); an untextured draw samples a 1x1 white
//      texture (colour times 1.0 is exact). RGBA8 everywhere, NEAREST or LINEAR, clamp to edge.
// Blend states as SFML 2.6's sf::BlendMode constants.
//
// State: every pass sets all the GL state this device relies on (establish()), so nothing is
// saved or restored around native GL work (runNative re-establishes it afterwards).
//
// Surfaces (#731 B6, plan-731 9.1): one context for every surface. It is made when the first
// surface is (createSurface), if there is a display, on that surface's window, or on a hidden
// window of its own for an offscreen surface (Sdl3Context.h); a window's surface makes the
// context current on its window to draw and present. Why then and not on the first draw: caps()
// must be answerable on any thread (a Texture made under mcrfpy.lock() checks
// max_texture_size), max_texture_size needs a context, and SDL makes windows and contexts on
// the device thread only, so a context made later could not be waited for by a thread that does
// not hold mcrfpy.lock() (tests/LEDGER-731.md, feat/window-object).

#include "render/DeviceFactory.h"
#include "render/RenderDevice.h"
#include "render/ShaderDialect.h"
#include "render/Texture.h"   // assertDeviceThread
#include "render/RenderContext.h"   // RenderContext::assertNotRecorded, assertNoRecordedWrite
#include "backend/sdl3/Sdl3Context.h"
#include "backend/sdl3/Sdl3GL.h"
#include "backend/sdl3/Sdl3Window.h"
#include "platform/Platform.h"
#include "platform/GLContext.h"   // gl::initGL in runNative (#731 B2)
#include "Display.h"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_video.h>

#include <cmath>
#include <cstddef>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace mcrf::render {

static_assert(sizeof(Vertex) == 20, "render::Vertex: 2 floats, 4 bytes, 2 floats");
static_assert(offsetof(Vertex, pos) == 0, "render::Vertex::pos");
static_assert(offsetof(Vertex, color) == 8, "render::Vertex::color");
static_assert(offsetof(Vertex, uv) == 12, "render::Vertex::uv");

namespace {

// ---- Shaders ------------------------------------------------------------------------------

// The version line (and precision) each of the two GLs takes. ES: highp everywhere, so the ES
// run computes what the core run computes (Q13).
const char* versionHeader(bool es)
{
    return es ? "#version 300 es\nprecision highp float;\nprecision highp sampler2D;\n"
              : "#version 330 core\n";
}

// The engine's vertex stage (fixed function, written out: plan 4.3 items 2 and 3).
const char* const kVertexBody =
    "layout(location = 0) in vec2 mcrf_a_pos;\n"
    "layout(location = 1) in vec4 mcrf_a_color;\n"
    "layout(location = 2) in vec2 mcrf_a_uv;\n"
    "uniform vec4 mcrf_mvp_x;\n"     // rows 0 and 1 of the model-view-projection matrix
    "uniform vec4 mcrf_mvp_y;\n"
    "uniform vec4 mcrf_tex_s;\n"     // rows 0 and 1 of SFML's texture matrix
    "uniform vec4 mcrf_tex_t;\n"
    "out vec2 mcrf_uv;\n"
    "out vec4 mcrf_color;\n"
    "void main() {\n"
    "    vec4 p = vec4(mcrf_a_pos, 0.0, 1.0);\n"
    "    gl_Position = vec4(dot(mcrf_mvp_x, p), dot(mcrf_mvp_y, p), 0.0, 1.0);\n"
    "    vec4 t = vec4(mcrf_a_uv, 0.0, 1.0);\n"
    "    mcrf_uv = vec2(dot(mcrf_tex_s, t), dot(mcrf_tex_t, t));\n"
    "    mcrf_color = mcrf_a_color;\n"
    "}\n";

// The dialect's prologue (render/ShaderDialect.h): what a user's fragment source is appended to.
// GLSL 3.30 and GLSL ES 3.00: the line after `#line N` is line N.
const char* const kFragmentPrologue =
    "uniform sampler2D mcrf_texture;\n"
    "in vec2 mcrf_uv;\n"
    "in vec4 mcrf_color;\n"
    "out vec4 mcrf_out;\n"
    "#line 1\n";

// The device's own fragment stage: GL_MODULATE.
const char* const kDefaultFragment =
    "void main() { mcrf_out = texture(mcrf_texture, mcrf_uv) * mcrf_color; }\n";

std::string infoLog(GLuint object, bool program)
{
    GLint len = 0;
    if (program) glGetProgramiv(object, GL_INFO_LOG_LENGTH, &len);
    else glGetShaderiv(object, GL_INFO_LOG_LENGTH, &len);
    std::string log(len > 0 ? std::size_t(len) : 0, '\0');
    if (len > 0) {
        if (program) glGetProgramInfoLog(object, len, nullptr, log.data());
        else glGetShaderInfoLog(object, len, nullptr, log.data());
    }
    while (!log.empty() && (log.back() == '\0' || log.back() == '\n')) log.pop_back();
    return log;
}

// Compiles one stage; ShaderError with the info log on failure.
GLuint compile(GLenum stage, const std::string& source, const char* what)
{
    GLuint sh = glCreateShader(stage);
    const char* src = source.c_str();
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = GL_FALSE;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (ok != GL_TRUE) {
        std::string log = infoLog(sh, false);
        glDeleteShader(sh);
        throw ShaderError("Failed to compile " + std::string(what) + ":\n" +
                          (log.empty() ? std::string("(no info log)") : log));
    }
    return sh;
}

// ---- Arithmetic (plan 4.3) ----------------------------------------------------------------

// A 4x4 matrix, column-major as GL and Mesa store it: m[col * 4 + row].
struct Mat4 {
    float m[16];
    float at(int row, int col) const { return m[col * 4 + row]; }
    float& at(int row, int col) { return m[col * 4 + row]; }
};

// sf::Transform(a00, a01, a02, a10, a11, a12, a20, a21, a22) as SFML lays it out.
Mat4 sfTransform(float a00, float a01, float a02, float a10, float a11, float a12,
                 float a20, float a21, float a22)
{
    Mat4 r;
    r.m[0] = a00; r.m[4] = a01; r.m[8]  = 0.f; r.m[12] = a02;
    r.m[1] = a10; r.m[5] = a11; r.m[9]  = 0.f; r.m[13] = a12;
    r.m[2] = 0.f; r.m[6] = 0.f; r.m[10] = 1.f; r.m[14] = 0.f;
    r.m[3] = a20; r.m[7] = a21; r.m[11] = 0.f; r.m[15] = a22;
    return r;
}

Mat4 sfTransform(const Affine2D& t)
{
    return sfTransform(t.a, t.b, t.tx, t.c, t.d, t.ty, 0.f, 0.f, 1.f);
}

// sf::View(rect).getTransform(): sf::View::reset, then View::getTransform with rotation 0.
Mat4 viewMatrix(const mcrf::FloatRect& world)
{
    const float cx = world.left + world.width / 2.f;
    const float cy = world.top + world.height / 2.f;
    const float sx = world.width, sy = world.height;
    const float angle = 0.f * 3.141592654f / 180.f;
    const float cosine = std::cos(angle);
    const float sine = std::sin(angle);
    const float tx = -cx * cosine - cy * sine + cx;
    const float ty = cx * sine - cy * cosine + cy;
    const float a = 2.f / sx;
    const float b = -2.f / sy;
    const float c = -a * cx;
    const float d = -b * cy;
    return sfTransform(a * cosine, a * sine, a * tx + c,
                       -b * sine, b * cosine, b * ty + d,
                       0.f, 0.f, 1.f);
}

// Mesa's _math_matrix_mul_matrix(product, a, b) for affine (3D-flagged) matrices: matmul34.
// Written operation for operation; the bottom row is (0, 0, 0, 1).
Mat4 mesaMul(const Mat4& a, const Mat4& b)
{
    Mat4 p;
    for (int i = 0; i < 3; ++i) {
        const float ai0 = a.at(i, 0), ai1 = a.at(i, 1), ai2 = a.at(i, 2), ai3 = a.at(i, 3);
        p.at(i, 0) = ai0 * b.at(0, 0) + ai1 * b.at(1, 0) + ai2 * b.at(2, 0);
        p.at(i, 1) = ai0 * b.at(0, 1) + ai1 * b.at(1, 1) + ai2 * b.at(2, 1);
        p.at(i, 2) = ai0 * b.at(0, 2) + ai1 * b.at(1, 2) + ai2 * b.at(2, 2);
        p.at(i, 3) = ai0 * b.at(0, 3) + ai1 * b.at(1, 3) + ai2 * b.at(2, 3) + ai3;
    }
    p.at(3, 0) = 0.f; p.at(3, 1) = 0.f; p.at(3, 2) = 0.f; p.at(3, 3) = 1.f;
    return p;
}

const Mat4 kIdentity = sfTransform(1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f);

// sf::Transform::transformPoint.
mcrf::Vector2f transformPoint(const Mat4& t, mcrf::Vector2f p)
{
    return {t.m[0] * p.x + t.m[4] * p.y + t.m[12], t.m[1] * p.x + t.m[5] * p.y + t.m[13]};
}

// The engine's blends as SFML 2.6's sf::BlendMode, as glBlendFuncSeparate factors (equation: add, both).
struct BlendFactors { GLenum src_rgb, dst_rgb, src_a, dst_a; };
BlendFactors blendFactors(Blend b)
{
    switch (b) {
        case Blend::Alpha:         return {GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA};
        case Blend::Add:           return {GL_SRC_ALPHA, GL_ONE, GL_ONE, GL_ONE};
        case Blend::CachePaint:    return {GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA};
        case Blend::Premultiplied: return {GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA};
    }
    throw DeviceError("Sdl3Device: unknown blend state");
}

void flipRows(std::uint8_t* pixels, unsigned width, unsigned height)
{
    const std::size_t row = std::size_t(width) * 4;
    std::vector<std::uint8_t> tmp(row);
    for (unsigned y = 0; y < height / 2; ++y) {
        std::uint8_t* a = pixels + row * y;
        std::uint8_t* b = pixels + row * (height - 1 - y);
        std::memcpy(tmp.data(), a, row);
        std::memcpy(a, b, row);
        std::memcpy(b, tmp.data(), row);
    }
}

const char* fboStatusName(GLenum s)
{
    switch (s) {
        case GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT:         return "incomplete attachment";
        case GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT: return "missing attachment";
        case GL_FRAMEBUFFER_UNSUPPORTED:                   return "unsupported";
        case GL_FRAMEBUFFER_INCOMPLETE_MULTISAMPLE:        return "incomplete multisample";
        case GL_FRAMEBUFFER_UNDEFINED:                     return "undefined";
        default:                                           return "incomplete";
    }
}

// ---- The device ---------------------------------------------------------------------------

class Sdl3Device final : public RenderDevice, public platform::sdl3::NativeWindowListener {
public:
    Sdl3Device() { platform::sdl3::setNativeWindowListener(this); }

    ~Sdl3Device() override
    {
        platform::sdl3::setNativeWindowListener(nullptr);
        if (!gl_) return;
        try {
            current();
        } catch (...) {
            // No window can carry the context: the one it was made on was destroyed before its
            // surface (GameEngine::cleanup() closes a window whose destroySurface() failed, and a
            // constructor that throws after createSurface() never runs cleanup()), or on the web,
            // where it cannot move (Sdl3Context.h). The deletes below are skipped rather than
            // made on a new hidden window: the context shares its objects with no other, so
            // destroying it (~GLContext) frees every texture, buffer and program it holds, and a
            // destructor must not make windows or throw. Nothing leaks.
            textures_.clear();
            gl_.reset();
            return;
        }
        for (auto& [id, t] : textures_) {
            if (t.fbo) glDeleteFramebuffers(1, &t.fbo);
            glDeleteTextures(1, &t.tex);
        }
        for (auto& [id, p] : programs_) glDeleteProgram(p.id);
        if (default_program_.id) glDeleteProgram(default_program_.id);
        if (vertex_shader_) glDeleteShader(vertex_shader_);
        if (white_) glDeleteTextures(1, &white_);
        if (scratch_fbo_) glDeleteFramebuffers(1, &scratch_fbo_);
        if (vbo_) glDeleteBuffers(1, &vbo_);
        if (vao_) glDeleteVertexArrays(1, &vao_);
        textures_.clear();
        gl_.reset();
    }

    const Caps& caps() const override
    {
        std::call_once(caps_once_, [this] {
            if (!gl_ && onDeviceThread()) const_cast<Sdl3Device*>(this)->ensureContext();
            if (!gl_)
                throw DeviceError("the render device's capabilities need its GL context, which the "
                                  "device thread has not made" +
                                  (context_error_.empty() ? std::string() : ": " + context_error_));
            auto c = std::make_unique<Caps>();
            c->rasterizer = true;
            c->render_targets = true;
            c->readback = true;
            c->shaders = true;
            c->native_gl = true;
            c->max_texture_size = max_texture_size_;
            c->shader_dialect = kShaderDialect;
            c->renderer = gl_->description();
            caps_ = std::move(c);
        });
        return *caps_;
    }

    // ---- Textures -----------------------------------------------------------------------

    TextureHandle createTexture(const TextureDesc& desc) override
    {
        assertDeviceThread("createTexture");
        ensureContext();
        if (desc.size.x == 0 || desc.size.y == 0)
            throw DeviceError("Sdl3Device: a texture needs a non-zero size");
        if (desc.render_target && desc.origin != Origin::TopLeft)
            throw DeviceError("Sdl3Device: a render target is drawn by the device, with a top-left origin");
        if (desc.size.x > max_texture_size_ || desc.size.y > max_texture_size_)
            throw DeviceError("Sdl3Device: could not create a " + std::to_string(desc.size.x) + "x" +
                              std::to_string(desc.size.y) + " texture: the maximum is " +
                              std::to_string(max_texture_size_));
        TextureSlot s;
        s.size = desc.size;
        s.origin = desc.origin;
        s.target = desc.render_target;
        s.tex = makeGLTexture(desc.size, desc.filter);
        if (s.target) {
            try {
                s.fbo = makeFramebuffer(s.tex, "a " + std::to_string(desc.size.x) + "x" +
                                                   std::to_string(desc.size.y) + " render target");
            } catch (...) {
                glDeleteTextures(1, &s.tex);
                throw;
            }
        }
        const TextureHandle h{next_texture_++};
        textures_.emplace(h.id, s);
        return h;
    }

    void destroyTexture(TextureHandle h) override
    {
        assertDeviceThread("destroyTexture");
        auto it = textures_.find(h.id);
        if (it == textures_.end())
            throw DeviceError("Sdl3Device::destroyTexture: no texture has id " + std::to_string(h.id));
        current();
        if (it->second.fbo) glDeleteFramebuffers(1, &it->second.fbo);
        glDeleteTextures(1, &it->second.tex);
        textures_.erase(it);
    }

    mcrf::Vector2u textureSize(TextureHandle h) const override
    {
        assertDeviceThread("textureSize");
        return slot(h, "textureSize").size;
    }

    void upload(TextureHandle h, mcrf::IntRect region, const std::uint8_t* rgba,
                std::size_t row_bytes) override
    {
        assertDeviceThread("upload");
        RenderContext::assertNotRecorded(h, "Sdl3Device::upload");   // #755 S8
        TextureSlot& s = slot(h, "upload");
        if (s.target) throw DeviceError("Sdl3Device::upload: a render target is drawn into, not uploaded to");
        if (s.origin != Origin::TopLeft)
            throw DeviceError("Sdl3Device::upload: a BottomLeft texture is written by native rendering only");
        if (region.left < 0 || region.top < 0 || region.width <= 0 || region.height <= 0 ||
            unsigned(region.left + region.width) > s.size.x || unsigned(region.top + region.height) > s.size.y)
            throw DeviceError("Sdl3Device::upload: region outside the texture");
        const std::size_t packed = std::size_t(region.width) * 4;
        if (!rgba) throw DeviceError("Sdl3Device::upload: no pixels");
        if (row_bytes < packed) throw DeviceError("Sdl3Device::upload: row_bytes shorter than a row");
        current();
        const std::uint8_t* src = rgba;
        std::vector<std::uint8_t> rows;
        if (row_bytes % 4 != 0) {   // GL_UNPACK_ROW_LENGTH counts pixels
            rows.resize(packed * region.height);
            for (int y = 0; y < region.height; ++y)
                std::memcpy(rows.data() + packed * y, rgba + row_bytes * y, packed);
            src = rows.data();
            row_bytes = packed;
        }
        glBindTexture(GL_TEXTURE_2D, s.tex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, GLint(row_bytes / 4));
        glTexSubImage2D(GL_TEXTURE_2D, 0, region.left, region.top, region.width, region.height,
                        GL_RGBA, GL_UNSIGNED_BYTE, src);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    Image read(TextureHandle h, mcrf::IntRect region) override
    {
        assertDeviceThread("read");
        RenderContext::assertNoRecordedWrite(h, "Sdl3Device::read");   // #755 S8
        const TextureSlot& s = slot(h, "read");
        if (region.left < 0 || region.top < 0 || region.width < 0 || region.height < 0 ||
            unsigned(region.left + region.width) > s.size.x || unsigned(region.top + region.height) > s.size.y)
            throw DeviceError("Sdl3Device: read region outside the texture");
        current();
        GLuint fbo = s.fbo;
        if (!fbo) {   // a plain texture: through the scratch framebuffer
            if (!scratch_fbo_) glGenFramebuffers(1, &scratch_fbo_);
            fbo = scratch_fbo_;
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s.tex, 0);
        }
        const bool bottom_up = s.target || s.origin == Origin::BottomLeft;
        const int gl_y = bottom_up ? int(s.size.y) - (region.top + region.height) : region.top;
        return readFramebuffer(fbo, mcrf::IntRect(region.left, gl_y, region.width, region.height),
                               bottom_up, "Sdl3Device::read");
    }

    Image readBackbuffer(SurfaceId id) override
    {
        assertDeviceThread("readBackbuffer");
        RenderContext::assertNoRecordedWrite(id, "Sdl3Device::readBackbuffer");   // #755 S8
        const SurfaceSlot& surf = surface(id, "readBackbuffer");
        if (surf.window) {
            acquireBackbuffer(id);
            const mcrf::Vector2u size = backbufferSize(id);
            return readFramebuffer(0, mcrf::IntRect(0, 0, int(size.x), int(size.y)), true,
                                   "Sdl3Device::readBackbuffer");
        }
        acquireBackbuffer(id);   // made here if nothing has drawn yet
        const TextureSlot& s = slot(surf.offscreen, "readBackbuffer");
        return readFramebuffer(s.fbo, mcrf::IntRect(0, 0, int(s.size.x), int(s.size.y)), true,
                               "Sdl3Device::readBackbuffer");
    }

    // ---- Shaders -------------------------------------------------------------------------

    ShaderHandle createShader(std::string_view fragment_source) override
    {
        assertDeviceThread("createShader");
        ensureContext();
        current();
        Program p = link(std::string(fragment_source), "the fragment shader");
        const ShaderHandle h{next_shader_++};
        programs_.emplace(h.id, std::move(p));
        return h;
    }

    void destroyShader(ShaderHandle h) override
    {
        assertDeviceThread("destroyShader");
        auto it = programs_.find(h.id);
        if (it == programs_.end())
            throw DeviceError("Sdl3Device::destroyShader: no shader has id " + std::to_string(h.id));
        current();
        glDeleteProgram(it->second.id);
        programs_.erase(it);
    }

    // ---- Surfaces (#731 B6) ----------------------------------------------------------------

    SurfaceId createSurface(platform::Window* window, mcrf::Vector2u offscreen_size) override
    {
        assertDeviceThread("createSurface");
        SurfaceSlot s;
        if (window) {
            SDL_Window* w = platform::sdl3::sdlWindowOf(*window);
            if (!w) throw DeviceError("Sdl3Device::createSurface: the window is not open");
            s.window = SDL_GetWindowID(w);
            if (!s.window)
                throw DeviceError(std::string("Sdl3Device::createSurface: SDL_GetWindowID failed: ") +
                                  SDL_GetError());
            for (const auto& [sid, other] : surfaces_)
                if (other.window == s.window)
                    throw DeviceError("Sdl3Device::createSurface: the window has a surface already");
        } else {
            if (offscreen_size.x == 0 || offscreen_size.y == 0)
                throw DeviceError("Sdl3Device: an offscreen surface needs a non-zero size");
            s.size = offscreen_size;
        }
        const SurfaceId id{next_surface_++};
        surfaces_.emplace(id.id, s);
        // The first surface makes the context, when there is a display, so that caps() can be
        // answered on any thread (the note at the top). With no display nothing can be drawn
        // and nothing is made: the first need raises (#451). A failure is kept and raised where
        // the context is first needed, not here: a run that never draws must not fail for it.
        if (!gl_ && mcrf::display_available()) {
            try {
                ensureContext();
            } catch (const std::exception& e) {
                context_error_ = e.what();
            }
        }
        return id;
    }

    void destroySurface(SurfaceId id) override
    {
        assertDeviceThread("destroySurface");
        auto it = surfaces_.find(id.id);
        if (it == surfaces_.end())
            throw DeviceError("Sdl3Device::destroySurface: no surface has id " + std::to_string(id.id));
        // The slot goes, and the device forgets the window, before anything here can throw: a
        // caller that reports the failure and closes the window anyway (GameEngine::cleanup())
        // leaves no surface naming it, and current() no window to look for.
        const SurfaceSlot s = it->second;
        surfaces_.erase(it);
        const bool was_home = gl_ && s.window && s.window == home_;
        if (was_home) home_ = 0;
        if (s.offscreen) destroyTexture(s.offscreen);
        if (!was_home) return;
#if defined(__EMSCRIPTEN__)
        // The WebGL context belongs to the canvas and cannot move (Sdl3Context.h): rehome() would
        // make a second SDL window, which is the same #canvas resized to 1x1, and then fail to
        // make the context current on it. It stays on the canvas, where the game's window was:
        // the device has no window left to draw on, and current() says so.
        homeless_ = true;
#else
        // The context outlives the window it was made on (Sdl3Context.h). Should this throw, the
        // context is still on the window being destroyed; current() then raises, as it is kept
        // by id (GLContext::makeCurrent).
        gl_->rehome();
#endif
    }

    // ---- Frames --------------------------------------------------------------------------

    void submit(const Frame& frame) override
    {
        assertDeviceThread("submit");
        if (frame.passes.empty()) return;
        ensureContext();
        current();
        prepare(frame);   // the vertices as they are drawn, and each command's draw
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(scratch_.size() * sizeof(Vertex)), nullptr, GL_STREAM_DRAW);
        if (!scratch_.empty())
            glBufferSubData(GL_ARRAY_BUFFER, 0, GLsizeiptr(scratch_.size() * sizeof(Vertex)), scratch_.data());
        for (const Pass& pass : frame.passes) {
            if (std::size_t(pass.first_cmd) + pass.cmd_count > frame.cmds.size())
                throw DeviceError("Sdl3Device::submit: a pass names commands outside the frame");
            establish();
            mcrf::Vector2u size;
            if (pass.target) {
                const TextureSlot& t = slot(pass.target, "submit");
                if (!t.target)
                    throw DeviceError("Sdl3Device::submit: texture " + std::to_string(pass.target.id) +
                                      " is not a render target");
                glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
                size = t.size;
            } else {
                acquireBackbuffer(frame.surface);
                glBindFramebuffer(GL_FRAMEBUFFER, backbufferFbo(frame.surface));
                size = backbufferSize(frame.surface);
            }
            // #732 S1: an opaque window's backbuffer keeps alpha 1 (its X11 visual has alpha):
            // cleared opaque, then alpha writes masked until the next pass's establish().
            const bool opaque = !pass.target && opaqueBackbuffer(frame.surface);
            if (pass.clear) {
                mcrf::Color c = *pass.clear;
                if (opaque) c.a = 255;
                glClearColor(c.r / 255.f, c.g / 255.f, c.b / 255.f, c.a / 255.f);
                glClear(GL_COLOR_BUFFER_BIT);
            }
            if (opaque) glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
            const mcrf::IntRect& vp = pass.view.viewport_px;
            glViewport(vp.left, int(size.y) - (vp.top + vp.height), vp.width, vp.height);
            const Mat4 projection = viewMatrix(pass.view.world);
            for (std::uint32_t i = 0; i < pass.cmd_count; ++i) {
                const std::uint32_t ci = pass.first_cmd + i;
                draw(frame, frame.cmds[ci], draws_[ci], projection);
            }
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    // Never makes the context or the offscreen backbuffer: a size query needs no display (#451).
    mcrf::Vector2u backbufferSize(SurfaceId id) const override
    {
        const SurfaceSlot& s = surface(id, "backbufferSize");
        return s.window ? platformWindow(s, "backbufferSize").size() : s.size;
    }

    void acquireBackbuffer(SurfaceId id) override
    {
        assertDeviceThread("acquireBackbuffer");
        ensureContext();
        SurfaceSlot& s = surface(id, "acquireBackbuffer");
        if (s.window) {
            platform::Window& pw = platformWindow(s, "acquireBackbuffer");
            SDL_Window* w = platform::sdl3::sdlWindowOf(pw);
            if (homeless_) current();   // raises: the context has no window (destroySurface)
            gl_->makeCurrent(w);
            // The window's vsync is a swap interval of the context current on it (Sdl3Window.h):
            // set once the context is first current there.
            if (!s.vsync_applied) {
                platform::sdl3::applyVsync(pw);
                s.vsync_applied = true;
            }
            return;
        }
        current();
        if (!s.offscreen) {
            TextureDesc d;
            d.size = s.size;
            d.render_target = true;
            s.offscreen = createTexture(d);
        }
    }

    void present(SurfaceId id) override
    {
        assertDeviceThread("present");
        const SurfaceSlot& s = surface(id, "present");
        if (!s.window) return;   // offscreen: nothing to show
        if (!gl_) return;        // nothing was drawn
        // The swap, then the window's frame limit (its setting, B3's: plan 7.1), as SFML's
        // display() slept after swapping.
        platform::Window& pw = platformWindow(s, "present");
        SDL_Window* w = platform::sdl3::sdlWindowOf(pw);
        if (homeless_) current();   // raises (destroySurface)
        gl_->makeCurrent(w);
        platform::sdl3::presenting(pw);   // #732 S1 (Q3): the first present maps the window
        gl_->swap(w);
        platform::sdl3::waitForFrameLimit(pw);
    }

    // ---- The composite slot (3D) ---------------------------------------------------------

    unsigned nativeTexture(TextureHandle h) override
    {
        assertDeviceThread("nativeTexture");
        return slot(h, "nativeTexture").tex;
    }

    void runNative(SurfaceId surf, TextureHandle h, const std::function<void()>& gl_work) override
    {
        assertDeviceThread("runNative");
        ensureContext();
        if (h) {
            const TextureSlot& t = slot(h, "runNative");
            if (!t.target)
                throw DeviceError("Sdl3Device::runNative: texture " + std::to_string(h.id) +
                                  " is not a render target");
            current();
            glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
        } else {
            acquireBackbuffer(surf);
            glBindFramebuffer(GL_FRAMEBUFFER, backbufferFbo(surf));
            if (opaqueBackbuffer(surf)) glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);   // #732 S1
        }
        // Nothing is saved: the next pass sets everything it relies on (establish), and so does
        // this, so native code that leaves state behind cannot reach a later draw (#583).
        try {
            // The 3D code's GL (platform/GLContext.cpp) on this device's context: a no-op after
            // the first success; the work asks gl::isGLReady() and reports a failure itself.
            gl::initGL();
            gl_work();
        } catch (...) {
            establish();
            throw;
        }
        establish();
    }

    // ---- #732 S1: a window's native window re-created in place (NativeWindowListener) -------

    void nativeWindowGoing(std::uint32_t id) override
    {
        // The context leaves the window it was made on before that window is destroyed, for
        // its hidden carrier; it moves onto the replacement (nativeWindowReplaced), so frames do
        // not switch it between the carrier and the window.
        if (gl_ && home_ == id) {
            gl_->rehome();
            home_ = 0;
            moved_from_ = id;
        }
    }

    void nativeWindowReplaced(std::uint32_t old_id, std::uint32_t new_id) override
    {
        for (auto& [sid, s] : surfaces_)
            if (s.window == old_id) {
                s.window = new_id;
                s.vsync_applied = false;   // a swap interval belongs to the window it was set on
            }
        if (gl_ && moved_from_ == old_id) {
            moved_from_ = 0;
            SDL_Window* w = SDL_GetWindowFromID(new_id);
            if (!w) throw DeviceError("Sdl3Device: the re-created window does not exist");
            gl_->moveHome(w);
            home_ = new_id;
        }
    }

private:
    // Whether `id`'s backbuffer is a window held opaque (#732 S1); offscreen surfaces are not.
    bool opaqueBackbuffer(SurfaceId id) const
    {
        const SurfaceSlot& s = surface(id, "backbuffer");
        return s.window && platform::sdl3::opaque(platformWindow(s, "backbuffer"));
    }

    struct TextureSlot {
        GLuint tex = 0;
        GLuint fbo = 0;          // render targets
        mcrf::Vector2u size;
        Origin origin = Origin::TopLeft;
        bool target = false;
    };
    struct Program {
        GLuint id = 0;
        GLint mvp_x = -1, mvp_y = -1, tex_s = -1, tex_t = -1;
        std::unordered_map<std::uint32_t, GLint> locations;   // interned uniform id -> location
    };
    struct SurfaceSlot {
        std::uint32_t window = 0;              // a window's surface (its SDL_WindowID), or
        mcrf::Vector2u size;                  // an offscreen one of this size,
        TextureHandle offscreen;              // its render target, made by acquireBackbuffer
        bool vsync_applied = false;           // a window's: its swap interval has been set
    };
    // How one command is drawn (prepare()).
    struct Draw {
        GLint first = 0;
        GLsizei count = 0;
        GLenum mode = GL_TRIANGLES;
        bool cpu_transformed = false;   // SFML's vertex cache: identity model-view
    };

    // Made on the window of the first surface, when that surface is a window's, else on a
    // hidden window of its own (Sdl3Context.h).
    void ensureContext()
    {
        if (gl_) return;
        assertDeviceThread("the GL context");
        const SurfaceSlot* home = nullptr;
        std::uint32_t first = 0;
        for (const auto& [sid, s] : surfaces_)
            if (!first || sid < first) { first = sid; home = &s; }
        SDL_Window* on = nullptr;
        if (home && home->window) on = platform::sdl3::sdlWindowOf(platformWindow(*home, "the GL context"));
        auto gl = std::make_unique<platform::sdl3::GLContext>(on);
        home_ = on ? home->window : 0;
        GLint max = 0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max);
        if (max <= 0) throw DeviceError("Sdl3Device: GL reports no maximum texture size");
        gl_ = std::move(gl);
        max_texture_size_ = unsigned(max);
        try {
            glGenVertexArrays(1, &vao_);
            glGenBuffers(1, &vbo_);
            glBindVertexArray(vao_);
            glBindBuffer(GL_ARRAY_BUFFER, vbo_);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                                  reinterpret_cast<const void*>(offsetof(Vertex, pos)));
            glEnableVertexAttribArray(1);
            glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Vertex),
                                  reinterpret_cast<const void*>(offsetof(Vertex, color)));
            glEnableVertexAttribArray(2);
            glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                                  reinterpret_cast<const void*>(offsetof(Vertex, uv)));
            vertex_shader_ = compile(GL_VERTEX_SHADER, std::string(versionHeader(gl_->es())) + kVertexBody,
                                     "the engine's vertex shader");
            default_program_ = link(kDefaultFragment, "the engine's fragment shader");
            const std::uint8_t white[4] = {255, 255, 255, 255};
            white_ = makeGLTexture({1, 1}, Filter::Nearest);
            glBindTexture(GL_TEXTURE_2D, white_);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, white);
            glBindTexture(GL_TEXTURE_2D, 0);
        } catch (const ShaderError& e) {
            gl_.reset();
            throw DeviceError(std::string("Sdl3Device: ") + e.what());
        } catch (...) {
            gl_.reset();
            throw;
        }
    }

    // The context, current on the window it was made on (home_), or on its own hidden one.
    void current()
    {
        if (!gl_) throw DeviceError("Sdl3Device: no GL context");
        if (homeless_)
            throw DeviceError("Sdl3Device: the GL context has no window: the WebGL context belongs "
                              "to the canvas, whose window's surface has been destroyed");
        SDL_Window* w = nullptr;
        if (home_) {
            w = SDL_GetWindowFromID(home_);
            if (!w)
                throw DeviceError("Sdl3Device: the window the GL context was made on has closed "
                                  "without its surface being destroyed first");
        }
        gl_->makeCurrent(w);
    }

    // The platform window of a window's surface, found by its SDL id: a window closed or freed
    // without destroySurface() raises here and is never dereferenced.
    platform::Window& platformWindow(const SurfaceSlot& s, const char* what) const
    {
        platform::Window* w = platform::sdl3::windowWithId(s.window);
        if (!w)
            throw DeviceError(std::string("Sdl3Device::") + what + ": the surface's window has closed "
                              "without its surface being destroyed first");
        return *w;
    }

    const SurfaceSlot& surface(SurfaceId id, const char* what) const
    {
        auto it = surfaces_.find(id.id);
        if (it == surfaces_.end())
            throw DeviceError(std::string("Sdl3Device::") + what + ": no surface has id " + std::to_string(id.id));
        return it->second;
    }
    SurfaceSlot& surface(SurfaceId id, const char* what)
    {
        return const_cast<SurfaceSlot&>(static_cast<const Sdl3Device*>(this)->surface(id, what));
    }

    GLuint backbufferFbo(SurfaceId id) const
    {
        const SurfaceSlot& s = surface(id, "backbuffer");
        if (s.window) return 0;
        return slot(s.offscreen, "backbuffer").fbo;
    }

    GLuint makeGLTexture(mcrf::Vector2u size, Filter filter)
    {
        GLuint tex = 0;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, GLsizei(size.x), GLsizei(size.y), 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, nullptr);
        const GLint f = filter == Filter::Linear ? GL_LINEAR : GL_NEAREST;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, f);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, f);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
        const GLenum err = glGetError();
        if (err != GL_NO_ERROR) {
            glDeleteTextures(1, &tex);
            throw DeviceError("Sdl3Device: could not create a " + std::to_string(size.x) + "x" +
                              std::to_string(size.y) + " texture (GL error " + std::to_string(err) + ")");
        }
        return tex;
    }

    GLuint makeFramebuffer(GLuint tex, const std::string& what)
    {
        GLuint fbo = 0;
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
        const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if (status != GL_FRAMEBUFFER_COMPLETE) {
            glDeleteFramebuffers(1, &fbo);
            throw DeviceError("Sdl3Device: could not create " + what + ": its framebuffer is " +
                              fboStatusName(status));
        }
        return fbo;
    }

    // `rect` in GL framebuffer coordinates (rows from the bottom of what is stored); bottom_up:
    // the stored rows run bottom to top, so they are reversed into the image's top-down order.
    Image readFramebuffer(GLuint fbo, mcrf::IntRect rect, bool bottom_up, const char* what)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (status != GL_FRAMEBUFFER_COMPLETE) {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            throw DeviceError(std::string(what) + ": the framebuffer cannot be read (" +
                              fboStatusName(status) + ")");
        }
        if (fbo == 0) glReadBuffer(GL_BACK);
        Image out(mcrf::Vector2u(unsigned(rect.width), unsigned(rect.height)), mcrf::Color::Transparent);
        if (rect.width > 0 && rect.height > 0) {
            glPixelStorei(GL_PACK_ALIGNMENT, 1);
            glReadPixels(rect.left, rect.top, rect.width, rect.height, GL_RGBA, GL_UNSIGNED_BYTE,
                         out.pixels());
            const GLenum err = glGetError();
            if (err != GL_NO_ERROR) {
                glBindFramebuffer(GL_FRAMEBUFFER, 0);
                throw DeviceError(std::string(what) + ": glReadPixels failed (GL error " +
                                  std::to_string(err) + ")");
            }
            if (bottom_up) flipRows(out.pixels(), unsigned(rect.width), unsigned(rect.height));
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return out;
    }

    Program link(const std::string& fragment_body, const char* what)
    {
        if (!gl_) throw DeviceError("Sdl3Device: no GL context");
        const std::string source = std::string(versionHeader(gl_->es())) + kFragmentPrologue + fragment_body;
        GLuint fs = compile(GL_FRAGMENT_SHADER, source, what);
        GLuint prog = glCreateProgram();
        glAttachShader(prog, vertex_shader_);
        glAttachShader(prog, fs);
        glLinkProgram(prog);
        glDetachShader(prog, vertex_shader_);
        glDetachShader(prog, fs);
        glDeleteShader(fs);
        GLint ok = GL_FALSE;
        glGetProgramiv(prog, GL_LINK_STATUS, &ok);
        if (ok != GL_TRUE) {
            std::string log = infoLog(prog, true);
            glDeleteProgram(prog);
            throw ShaderError("Failed to link " + std::string(what) + ":\n" +
                              (log.empty() ? std::string("(no info log)") : log));
        }
        Program p;
        p.id = prog;
        p.mvp_x = glGetUniformLocation(prog, "mcrf_mvp_x");
        p.mvp_y = glGetUniformLocation(prog, "mcrf_mvp_y");
        p.tex_s = glGetUniformLocation(prog, "mcrf_tex_s");
        p.tex_t = glGetUniformLocation(prog, "mcrf_tex_t");
        glUseProgram(prog);
        const GLint sampler = glGetUniformLocation(prog, "mcrf_texture");
        if (sampler >= 0) glUniform1i(sampler, 0);   // the draw's texture is on unit 0
        glUseProgram(0);
        return p;
    }

    // All the state this device relies on (plan 4.2). Called at the start of every pass and
    // after native GL work.
    void establish()
    {
        glBindVertexArray(vao_);
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
        glActiveTexture(GL_TEXTURE0);
        glEnable(GL_BLEND);
        glBlendEquation(GL_FUNC_ADD);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_STENCIL_TEST);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glUseProgram(0);
        bound_program_ = 0;
        bound_texture_ = 0;
        blend_known_ = false;
    }

    // The frame's vertices as they are drawn (scratch_), and how each command is drawn
    // (draws_): plan 4.3 items 2-4.
    void prepare(const Frame& frame)
    {
        scratch_.clear();
        scratch_.reserve(frame.vertices.size());
        draws_.assign(frame.cmds.size(), Draw{});
        for (std::size_t ci = 0; ci < frame.cmds.size(); ++ci) {
            const DrawCmd& cmd = frame.cmds[ci];
            if (std::size_t(cmd.first_vertex) + cmd.vertex_count > frame.vertices.size() ||
                std::size_t(cmd.uniforms.first) + cmd.uniforms.count > frame.uniforms.size())
                throw DeviceError("Sdl3Device::submit: a command names data outside the frame");
            if (cmd.scissor)
                throw DeviceError("Sdl3Device::submit: DrawCmd::scissor is reserved and not implemented");
            const Vertex* v = frame.vertices.data() + cmd.first_vertex;
            Draw& d = draws_[ci];
            d.first = GLint(scratch_.size());
            // Item 4: six vertices that are the two triangles of a strip (v3 = v2, v4 = v1).
            if (!cmd.as_list && cmd.vertex_count == 6 && std::memcmp(&v[3], &v[2], sizeof(Vertex)) == 0 &&
                std::memcmp(&v[4], &v[1], sizeof(Vertex)) == 0) {
                scratch_.push_back(v[0]);
                scratch_.push_back(v[1]);
                scratch_.push_back(v[2]);
                scratch_.push_back(v[5]);
                d.count = 4;
                d.mode = GL_TRIANGLE_STRIP;
            } else {
                scratch_.insert(scratch_.end(), v, v + cmd.vertex_count);
                d.count = GLsizei(cmd.vertex_count);
                d.mode = GL_TRIANGLES;
            }
            Vertex* out = scratch_.data() + d.first;
            // Item 3: a BottomLeft plain texture's v turned about its height.
            if (cmd.texture) {
                const TextureSlot& t = slot(cmd.texture, "draw");
                if (!t.target && t.origin == Origin::BottomLeft) {
                    const float h = static_cast<float>(t.size.y);
                    for (GLsizei i = 0; i < d.count; ++i) out[i].uv.y = h - out[i].uv.y;
                }
            }
            // Item 2: sf::RenderTarget::draw pre-transforms 4 vertices or fewer.
            if (d.count <= 4) {
                const Mat4 t = sfTransform(cmd.transform);
                for (GLsizei i = 0; i < d.count; ++i) out[i].pos = transformPoint(t, out[i].pos);
                d.cpu_transformed = true;
            }
        }
    }

    void draw(const Frame& frame, const DrawCmd& cmd, const Draw& d, const Mat4& projection)
    {
        Program* prog = &default_program_;
        if (cmd.pipeline.shader) {
            auto it = programs_.find(cmd.pipeline.shader.id);
            if (it == programs_.end())
                throw DeviceError("Sdl3Device::draw: no shader has id " + std::to_string(cmd.pipeline.shader.id));
            prog = &it->second;
        } else if (cmd.uniforms.count) {
            throw DeviceError("Sdl3Device: uniforms given to a draw without a shader");
        }
        if (bound_program_ != prog->id) {
            glUseProgram(prog->id);
            bound_program_ = prog->id;
        }

        // The texture and its matrix (item 3).
        GLuint tex = white_;
        float s_row[4] = {1.f, 0.f, 0.f, 0.f};
        float t_row[4] = {0.f, 1.f, 0.f, 0.f};
        if (cmd.texture) {
            const TextureSlot& t = slot(cmd.texture, "draw");
            tex = t.tex;
            s_row[0] = 1.f / static_cast<float>(t.size.x);
            t_row[1] = 1.f / static_cast<float>(t.size.y);
            if (t.target) {   // sf::Texture::m_pixelsFlipped
                t_row[1] = -t_row[1];
                t_row[3] = static_cast<float>(t.size.y) / static_cast<float>(t.size.y);
            }
        }
        if (bound_texture_ != tex) {
            glBindTexture(GL_TEXTURE_2D, tex);
            bound_texture_ = tex;
        }
        glUniform4fv(prog->tex_s, 1, s_row);
        glUniform4fv(prog->tex_t, 1, t_row);

        // Positions (item 2).
        const Mat4 mvp = mesaMul(projection, d.cpu_transformed ? kIdentity : sfTransform(cmd.transform));
        const float x_row[4] = {mvp.at(0, 0), mvp.at(0, 1), mvp.at(0, 2), mvp.at(0, 3)};
        const float y_row[4] = {mvp.at(1, 0), mvp.at(1, 1), mvp.at(1, 2), mvp.at(1, 3)};
        glUniform4fv(prog->mvp_x, 1, x_row);
        glUniform4fv(prog->mvp_y, 1, y_row);

        // The draw's uniform snapshot, in order (a later value of a name wins). A name the
        // snapshot leaves out keeps the program's last value (GL's own uniform state).
        const Uniform* uniforms = frame.uniforms.data() + cmd.uniforms.first;
        for (std::uint32_t i = 0; i < cmd.uniforms.count; ++i) {
            const Uniform& u = uniforms[i];
            GLint loc;
            auto it = prog->locations.find(u.name);
            if (it != prog->locations.end()) {
                loc = it->second;
            } else {
                loc = glGetUniformLocation(prog->id, uniformName(u.name).c_str());
                prog->locations.emplace(u.name, loc);
            }
            if (loc < 0) continue;   // not in the program (unused names are optimised away)
            switch (u.count) {
                case 1: glUniform1f(loc, u.v[0]); break;
                case 2: glUniform2f(loc, u.v[0], u.v[1]); break;
                case 3: glUniform3f(loc, u.v[0], u.v[1], u.v[2]); break;
                case 4: glUniform4f(loc, u.v[0], u.v[1], u.v[2], u.v[3]); break;
                default:
                    throw DeviceError("Sdl3Device: uniform '" + uniformName(u.name) + "' has " +
                                      std::to_string(u.count) + " components (1-4)");
            }
        }

        if (!blend_known_ || blend_ != cmd.pipeline.blend) {
            const BlendFactors f = blendFactors(cmd.pipeline.blend);
            glBlendFuncSeparate(f.src_rgb, f.dst_rgb, f.src_a, f.dst_a);
            blend_ = cmd.pipeline.blend;
            blend_known_ = true;
        }
        if (d.count > 0) glDrawArrays(d.mode, d.first, d.count);
    }

    const TextureSlot& slot(TextureHandle h, const char* what) const
    {
        auto it = textures_.find(h.id);
        if (it == textures_.end())
            throw DeviceError(std::string("Sdl3Device::") + what + ": no texture has id " + std::to_string(h.id));
        return it->second;
    }
    TextureSlot& slot(TextureHandle h, const char* what)
    {
        return const_cast<TextureSlot&>(static_cast<const Sdl3Device*>(this)->slot(h, what));
    }

    std::unordered_map<std::uint32_t, SurfaceSlot> surfaces_;
    std::uint32_t next_surface_ = 1;
    // The SDL_WindowID of the window the context was made on; 0: its own hidden one. An id, not
    // a pointer: the window may be destroyed before its surface (current() then raises).
    std::uint32_t home_ = 0;
    std::uint32_t moved_from_ = 0;   // #732 S1: home_ before a re-create moved the context off it
    bool homeless_ = false;   // web: the home window's surface was destroyed (destroySurface)
    std::unique_ptr<platform::sdl3::GLContext> gl_;
    std::string context_error_;
    unsigned max_texture_size_ = 0;
    mutable std::once_flag caps_once_;
    mutable std::unique_ptr<Caps> caps_;

    GLuint vao_ = 0, vbo_ = 0, vertex_shader_ = 0, white_ = 0, scratch_fbo_ = 0;
    Program default_program_;
    std::unordered_map<std::uint32_t, TextureSlot> textures_;
    std::unordered_map<std::uint32_t, Program> programs_;
    std::uint32_t next_texture_ = 1, next_shader_ = 1;

    // submit()'s scratch and its per-submit state cache.
    std::vector<Vertex> scratch_;
    std::vector<Draw> draws_;
    GLuint bound_program_ = 0, bound_texture_ = 0;
    Blend blend_ = Blend::Alpha;
    bool blend_known_ = false;
};

} // namespace

std::unique_ptr<RenderDevice> createDevice()
{
    return std::make_unique<Sdl3Device>();
}

} // namespace mcrf::render
