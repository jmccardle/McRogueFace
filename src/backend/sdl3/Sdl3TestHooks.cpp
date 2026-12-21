// Sdl3TestHooks.cpp -- the SDL3 backend drawing render_context_probe's cases directly, in raw
// GL (#731, plan 11.2): testhooks/BackendReference.h. Compiled only into a test-hooks build.
//
// This is the reference the engine's RenderContext and Sdl3Device are compared against byte for
// byte, so it is written independently of Sdl3Device.cpp: its own program, buffer, framebuffer
// and matrices, and the blend states spelled out again. What it shares with the device is the
// specification both copy from SFML 2.6 (plan 4.3): the default view's projection, positions
// of 4 vertices or fewer transformed on the CPU (sf::RenderTarget::draw), texture coordinates
// in texels through sf::Texture's matrix, rows of the projection and texture matrices dotted
// with (x, y, 0, 1) as fixed function does, texel times colour, a bottom-up render target.
// It uses the device's GL context (one per process), which it reaches by asking the device
// for its caps on the device thread.
#include "testhooks/BackendReference.h"
#include "backend/sdl3/Sdl3GL.h"
#include "render/RenderDevice.h"
#include "render/Texture.h"   // currentDevice
#include "render/DeviceFactory.h"   // window_gone: a device of its own
#include "platform/Platform.h"

#include <cmath>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace mcrf::testhooks::reference {

namespace {

namespace R = mcrf::render;

const char* const kVS =
    "layout(location = 0) in vec2 pos;\n"
    "layout(location = 1) in vec4 col;\n"
    "layout(location = 2) in vec2 tc;\n"
    "uniform vec4 m0; uniform vec4 m1;\n"
    "uniform vec4 t0; uniform vec4 t1;\n"
    "out vec2 v_tc; out vec4 v_col;\n"
    "void main() {\n"
    "    vec4 p = vec4(pos, 0.0, 1.0);\n"
    "    gl_Position = vec4(dot(m0, p), dot(m1, p), 0.0, 1.0);\n"
    "    vec4 q = vec4(tc, 0.0, 1.0);\n"
    "    v_tc = vec2(dot(t0, q), dot(t1, q));\n"
    "    v_col = col;\n"
    "}\n";
const char* const kFS =
    "uniform sampler2D tex;\n"
    "uniform bool textured;\n"
    "in vec2 v_tc; in vec4 v_col;\n"
    "out vec4 o;\n"
    "void main() { o = textured ? texture(tex, v_tc) * v_col : v_col; }\n";

bool isES()
{
    // GL_VERSION of an ES context starts "OpenGL ES" (GLES 3.0 spec 6.1.5).
    const char* v = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    return v && std::strncmp(v, "OpenGL ES", 9) == 0;
}

GLuint stage(GLenum type, const char* body)
{
    const std::string src = std::string(isES() ? "#version 300 es\nprecision highp float;\nprecision highp sampler2D;\n"
                                               : "#version 330 core\n") + body;
    GLuint s = glCreateShader(type);
    const char* p = src.c_str();
    glShaderSource(s, 1, &p, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) throw std::runtime_error("reference: shader does not compile");
    return s;
}

// The default view of a w x h target (sf::View::getTransform, rotation 0), rows 0 and 1.
struct Rows { float x[4], y[4]; };
Rows projection(mcrf::Vector2u size)
{
    const float a = 2.f / float(size.x), b = -2.f / float(size.y);
    const float cx = float(size.x) / 2.f, cy = float(size.y) / 2.f;
    return {{a, 0.f, 0.f, -a * cx}, {0.f, b, 0.f, -b * cy}};
}

// x' = a*x + b*y + tx, as sf::Transform::transformPoint.
mcrf::Vector2f apply(const R::Affine2D& t, mcrf::Vector2f p)
{
    return {t.a * p.x + t.b * p.y + t.tx, t.c * p.x + t.d * p.y + t.ty};
}

// One offscreen draw: a fresh bottom-up target cleared with bg, the vertices drawn as `mode`
// (already in target coordinates), read back top-down.
struct Scene {
    mcrf::Vector2u size;
    GLuint target = 0, fbo = 0, prog = 0, vao = 0, vbo = 0, tex = 0;

    Scene(mcrf::Vector2u s, mcrf::Color bg) : size(s)
    {
        R::RenderDevice* dev = R::currentDevice();
        if (!dev) throw std::runtime_error("reference: no render device");
        (void)dev->caps();   // makes the device's GL context, current on this thread
        glGenTextures(1, &target);
        glBindTexture(GL_TEXTURE_2D, target);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, GLsizei(s.x), GLsizei(s.y), 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            throw std::runtime_error("no render target");
        glViewport(0, 0, GLsizei(s.x), GLsizei(s.y));
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glClearColor(bg.r / 255.f, bg.g / 255.f, bg.b / 255.f, bg.a / 255.f);
        glClear(GL_COLOR_BUFFER_BIT);
        GLuint vs = stage(GL_VERTEX_SHADER, kVS), fs = stage(GL_FRAGMENT_SHADER, kFS);
        prog = glCreateProgram();
        glAttachShader(prog, vs);
        glAttachShader(prog, fs);
        glLinkProgram(prog);
        glDeleteShader(vs);
        glDeleteShader(fs);
        GLint ok = 0;
        glGetProgramiv(prog, GL_LINK_STATUS, &ok);
        if (!ok) throw std::runtime_error("reference: program does not link");
        glGenVertexArrays(1, &vao);
        glGenBuffers(1, &vbo);
    }

    ~Scene()
    {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glBindVertexArray(0);
        glUseProgram(0);
        glDeleteBuffers(1, &vbo);
        glDeleteVertexArrays(1, &vao);
        glDeleteProgram(prog);
        if (tex) glDeleteTextures(1, &tex);
        glDeleteFramebuffers(1, &fbo);
        glDeleteTextures(1, &target);
    }

    void texture(const std::uint8_t* rgba, mcrf::Vector2u ts)
    {
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, GLsizei(ts.x), GLsizei(ts.y), 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, GLsizei(ts.x), GLsizei(ts.y), GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        tex_size = ts;
    }
    mcrf::Vector2u tex_size;

    // `model`: the model-view rows (identity when the positions were transformed on the CPU).
    void draw(const R::Vertex* v, std::size_t n, GLenum mode, GLenum src_rgb, GLenum dst_rgb,
              GLenum src_a, GLenum dst_a)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glUseProgram(prog);
        glBindVertexArray(vao);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(n * sizeof(R::Vertex)), v, GL_STREAM_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 20, reinterpret_cast<const void*>(0));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, 20, reinterpret_cast<const void*>(8));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 20, reinterpret_cast<const void*>(12));
        const Rows p = projection(size);
        glUniform4fv(glGetUniformLocation(prog, "m0"), 1, p.x);
        glUniform4fv(glGetUniformLocation(prog, "m1"), 1, p.y);
        const float t0[4] = {tex ? 1.f / float(tex_size.x) : 1.f, 0.f, 0.f, 0.f};
        const float t1[4] = {0.f, tex ? 1.f / float(tex_size.y) : 1.f, 0.f, 0.f};
        glUniform4fv(glGetUniformLocation(prog, "t0"), 1, t0);
        glUniform4fv(glGetUniformLocation(prog, "t1"), 1, t1);
        glUniform1i(glGetUniformLocation(prog, "tex"), 0);
        glUniform1i(glGetUniformLocation(prog, "textured"), tex ? 1 : 0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, tex);
        glEnable(GL_BLEND);
        glBlendEquation(GL_FUNC_ADD);
        glBlendFuncSeparate(src_rgb, dst_rgb, src_a, dst_a);
        glDrawArrays(mode, 0, GLsizei(n));
    }

    mcrf::Image read()
    {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        mcrf::Image img(size, mcrf::Color::Transparent);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, GLsizei(size.x), GLsizei(size.y), GL_RGBA, GL_UNSIGNED_BYTE, img.pixels());
        // stored bottom-up: the image is top-down
        const std::size_t row = std::size_t(size.x) * 4;
        std::vector<std::uint8_t> tmp(row);
        for (unsigned y = 0; y < size.y / 2; ++y) {
            std::uint8_t* a = img.pixels() + row * y;
            std::uint8_t* b = img.pixels() + row * (size.y - 1 - y);
            std::memcpy(tmp.data(), a, row);
            std::memcpy(a, b, row);
            std::memcpy(b, tmp.data(), row);
        }
        return img;
    }
};

// The four blend states (#562/#563), spelled out here, independently of Sdl3Device.cpp.
void factors(R::Blend b, GLenum& sr, GLenum& dr, GLenum& sa, GLenum& da)
{
    switch (b) {
        case R::Blend::Alpha:         sr = GL_SRC_ALPHA; dr = GL_ONE_MINUS_SRC_ALPHA; sa = GL_ONE; da = GL_ONE_MINUS_SRC_ALPHA; return;
        case R::Blend::Add:           sr = GL_SRC_ALPHA; dr = GL_ONE; sa = GL_ONE; da = GL_ONE; return;
        case R::Blend::CachePaint:    sr = GL_SRC_ALPHA; dr = GL_ONE_MINUS_SRC_ALPHA; sa = GL_ONE; da = GL_ONE_MINUS_SRC_ALPHA; return;
        case R::Blend::Premultiplied: sr = GL_ONE; dr = GL_ONE_MINUS_SRC_ALPHA; sa = GL_ONE; da = GL_ONE_MINUS_SRC_ALPHA; return;
    }
    throw std::logic_error("reference::factors: unknown blend state");
}

} // namespace

mcrf::Image triangles(mcrf::Vector2u size, mcrf::Color bg, const render::Vertex* vertices,
                      std::size_t count, const render::Affine2D& xf)
{
    if (count > 4) throw std::logic_error("reference::triangles: the probe draws 4 vertices or fewer");
    Scene s(size, bg);
    std::vector<R::Vertex> v(vertices, vertices + count);
    for (R::Vertex& p : v) p.pos = apply(xf, p.pos);   // sf::RenderTarget's vertex cache
    s.draw(v.data(), v.size(), GL_TRIANGLES, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE,
           GL_ONE_MINUS_SRC_ALPHA);
    return s.read();
}

mcrf::Image texturedList(mcrf::Vector2u size, mcrf::Color bg, const render::Vertex* vertices,
                         std::size_t count, render::Blend blend, const std::uint8_t* rgba,
                         mcrf::Vector2u tex_size)
{
    if (count <= 4) throw std::logic_error("reference::texturedList: the probe draws more than 4 vertices");
    Scene s(size, bg);
    s.texture(rgba, tex_size);
    GLenum sr, dr, sa, da;
    factors(blend, sr, dr, sa, da);
    s.draw(vertices, count, GL_TRIANGLES, sr, dr, sa, da);
    return s.read();
}

mcrf::Image sprite(mcrf::Vector2u size, mcrf::Color bg, const std::uint8_t* rgba,
                   mcrf::Vector2u tex_size, mcrf::IntRect src, mcrf::Vector2f pos,
                   mcrf::Vector2f scale, float degrees, mcrf::Color color)
{
    Scene s(size, bg);
    s.texture(rgba, tex_size);
    // sf::Transformable::getTransform, origin (0, 0).
    const float angle = -degrees * 3.141592654f / 180.f;
    const float cosine = std::cos(angle), sine = std::sin(angle);
    const float sxc = scale.x * cosine, syc = scale.y * cosine;
    const float sxs = scale.x * sine, sys = scale.y * sine;
    const float tx = -0.f * sxc - 0.f * sys + pos.x;
    const float ty = 0.f * sxs - 0.f * syc + pos.y;
    const R::Affine2D t{sxc, sys, tx, -sxs, syc, ty};
    // sf::Sprite's strip: (0,0) (0,h) (w,0) (w,h), texture coordinates from the rect.
    const float w = float(std::abs(src.width)), h = float(std::abs(src.height));
    const float l = float(src.left), r = l + float(src.width);
    const float top = float(src.top), bot = top + float(src.height);
    R::Vertex v[4] = {
        {{0.f, 0.f}, color, {l, top}},
        {{0.f, h}, color, {l, bot}},
        {{w, 0.f}, color, {r, top}},
        {{w, h}, color, {r, bot}},
    };
    for (R::Vertex& p : v) p.pos = apply(t, p.pos);   // 4 vertices: the vertex cache
    s.draw(v, 4, GL_TRIANGLE_STRIP, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    return s.read();
}

void make_unreadable(render::RenderDevice& device, render::TextureHandle target)
{
    const GLuint tex = device.nativeTexture(target);   // throws for an unknown handle
    while (glGetError() != GL_NO_ERROR) {}             // only this call's error below
    GLint prev = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 0, 0, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glBindTexture(GL_TEXTURE_2D, GLuint(prev));
    const GLenum err = glGetError();
    if (err != GL_NO_ERROR)
        throw std::runtime_error("make_unreadable: redefining the texture failed (GL error " +
                                 std::to_string(err) + ")");
}

// A window and a device of the probe's own, the device's context made on that window (its
// first surface), then the window freed with its surface still there. Before #731 B6's fix the
// device kept the window by pointer and used it after it was freed (ASan: heap-use-after-free).
WindowGoneReport window_gone()
{
    namespace P = mcrf::platform;
    const auto open = [] {
        std::unique_ptr<P::Window> w = P::createWindow();
        P::WindowDesc d;
        d.size = {64, 48};
        d.title = "window_gone probe";
        d.style = P::WindowStyle::Fixed;
        w->create(d);
        return w;
    };
    WindowGoneReport r;
    {
        std::unique_ptr<P::Window> win = open();
        std::unique_ptr<R::RenderDevice> dev = R::createDevice();
        const R::SurfaceId surf = dev->createSurface(win.get(), {});
        (void)dev->caps();   // the context, made on win (throws if it could not be)
        win.reset();         // freed, surface and all
        try {
            dev->acquireBackbuffer(surf);
        } catch (const R::DeviceError& e) {
            r.acquire_error = e.what();
        }
        R::TextureDesc td;
        td.size = {2, 2};
        try {
            dev->destroyTexture(dev->createTexture(td));
        } catch (const R::DeviceError& e) {
            r.texture_error = e.what();
        }
        dev->destroySurface(surf);   // moves the context to a hidden window of its own
        const R::TextureHandle t = dev->createTexture(td);
        const std::uint8_t px[16] = {10, 20, 30, 255, 40, 50, 60, 255, 70, 80, 90, 255, 1, 2, 3, 255};
        dev->upload(t, mcrf::IntRect(0, 0, 2, 2), px, 8);
        const mcrf::Image back = dev->read(t, mcrf::IntRect(0, 0, 2, 2));
        r.recovered = std::memcmp(back.pixels(), px, sizeof px) == 0;
        dev->destroyTexture(t);
    }
    {
        std::unique_ptr<P::Window> win = open();
        std::unique_ptr<R::RenderDevice> dev = R::createDevice();
        dev->createSurface(win.get(), {});
        (void)dev->caps();
        win.reset();
        dev.reset();   // ~Sdl3Device with its home window gone
        r.torn_down = true;
    }
    return r;
}

} // namespace mcrf::testhooks::reference
