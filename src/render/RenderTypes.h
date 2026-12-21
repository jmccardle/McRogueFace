#pragma once
// #755: the render interface's value types (plan-755 §2.1). Engine code; no backend header
// may be included here (lint rule backend-leak, tools/lint_bindings.py).
//
// A backend implements RenderDevice (RenderDevice.h) over these types; engine code reaches
// the device through RenderContext (RenderContext.h).

#include "Common.h"   // mcrf::Vector2f, mcrf::Color, ... (#754); engine structs from S11
#include "render/Image.h"

#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mcrf::render {

// Position 2f, colour 4ub, texture coordinates 2f: 20 bytes, sf::Vertex's layout (the SDL3
// device uploads vertex arrays as they are).
// uv is in texels, origin at the top-left of the texture.
// A default vertex is SFML's: at (0, 0), white, texture coordinates (0, 0).
struct Vertex {
    mcrf::Vector2f pos;
    mcrf::Color color = mcrf::Color::White;
    mcrf::Vector2f uv;

    Vertex() = default;
    Vertex(mcrf::Vector2f p, mcrf::Color c, mcrf::Vector2f t = {0.f, 0.f}) : pos(p), color(c), uv(t) {}
};

// A 2D affine transform, row-major 2x3:  x' = a*x + b*y + tx,  y' = c*x + d*y + ty.
// Replaces sf::Transform; every operation computes exactly what sf::Transform computes.
struct Affine2D {
    float a = 1.f, b = 0.f, tx = 0.f;
    float c = 0.f, d = 1.f, ty = 0.f;

    static Affine2D translate(mcrf::Vector2f t) { return {1.f, 0.f, t.x, 0.f, 1.f, t.y}; }
    // Degrees, clockwise on screen (y down), about `about`: as sf::Transform::rotate.
    static Affine2D rotate(float degrees, mcrf::Vector2f about = {0.f, 0.f}) {
        const float rad = degrees * 3.141592654f / 180.f;
        const float cs = std::cos(rad), sn = std::sin(rad);
        return {cs, -sn, about.x * (1 - cs) + about.y * sn,
                sn,  cs, about.y * (1 - cs) - about.x * sn};
    }
    static Affine2D scale(mcrf::Vector2f f, mcrf::Vector2f about = {0.f, 0.f}) {
        return {f.x, 0.f, about.x * (1 - f.x), 0.f, f.y, about.y * (1 - f.y)};
    }
    // (*this * r) applies r first, then *this (as sf::Transform::combine).
    Affine2D operator*(const Affine2D& r) const {
        return {a * r.a + b * r.c, a * r.b + b * r.d, a * r.tx + b * r.ty + tx,
                c * r.a + d * r.c, c * r.b + d * r.d, c * r.tx + d * r.ty + ty};
    }
    mcrf::Vector2f apply(mcrf::Vector2f p) const { return {a * p.x + b * p.y + tx, c * p.x + d * p.y + ty}; }
    // A singular transform has no inverse; like sf::Transform::getInverse, it yields identity.
    Affine2D inverse() const {
        const float det = a * d - b * c;
        if (det == 0.f) return {};
        return {d / det, -b / det, (b * ty - d * tx) / det,
                -c / det, a / det, (c * tx - a * ty) / det};
    }
    bool isIdentity() const { return a == 1.f && b == 0.f && tx == 0.f && c == 0.f && d == 1.f && ty == 0.f; }
};

// The four blend states the engine uses (#562/#563): alpha blending, additive, CachePaint
// (paint into a cache texture: stores premultiplied colour; stored alpha accumulates as
// a + (1-a)*dst_a) and Premultiplied (composite a premultiplied texture: ONE,
// ONE_MINUS_SRC_ALPHA). The backend defines their factors (Sdl3Device.cpp).
enum class Blend : std::uint8_t { Alpha, Add, CachePaint, Premultiplied };
enum class Filter : std::uint8_t { Nearest, Linear };

struct TextureHandle {
    std::uint32_t id = 0;
    explicit operator bool() const { return id != 0; }
    bool operator==(TextureHandle o) const { return id == o.id; }
    bool operator!=(TextureHandle o) const { return id != o.id; }
};
struct ShaderHandle {
    std::uint32_t id = 0;
    explicit operator bool() const { return id != 0; }
    bool operator==(ShaderHandle o) const { return id == o.id; }
    bool operator!=(ShaderHandle o) const { return id != o.id; }
};
// A surface (#731 B6, plan-731 9.1): where one window's finished frames go, its backbuffer.
// RenderDevice::createSurface makes one for a platform window, or an offscreen one (headless,
// and the second context of a test). One device draws on every surface, so a texture, shader
// or glyph page is usable in every window (as SDL_GPU acquires a swapchain texture per window).
struct SurfaceId {
    std::uint32_t id = 0;
    explicit operator bool() const { return id != 0; }
    bool operator==(SurfaceId o) const { return id == o.id; }
    bool operator!=(SurfaceId o) const { return id != o.id; }
};

// Where a texture's first stored row is. Engine texture coordinates (Vertex::uv, read(),
// upload()) always have a top-left origin; the device turns them for a BottomLeft texture.
//   TopLeft:    uploaded images, and render targets the device draws into.
//   BottomLeft: rows written bottom-up by native GL rendering into a framebuffer that has
//               the texture as its colour attachment (the 3D composite slot, §2.6: GL rows
//               run bottom-up). Such a texture is drawn into by native code only, never
//               uploaded to.
enum class Origin : std::uint8_t { TopLeft, BottomLeft };

// A render target is a texture created with render_target = true; the backbuffer is the
// device's own (a null TextureHandle where a target is expected).
struct TextureDesc {
    mcrf::Vector2u size;
    Filter filter = Filter::Nearest;
    bool render_target = false;
    Origin origin = Origin::TopLeft;   // BottomLeft only for a plain texture (not render_target)
};

// Uniform names are interned once (internUniform) and carried as ids.
std::uint32_t internUniform(std::string_view name);
const std::string& uniformName(std::uint32_t id);   // throws std::out_of_range for an unknown id

// One uniform value: count floats (1-4) of v, a float or a vec2/vec3/vec4. Snapshotted per
// draw (RenderContext::uniforms) and applied by the device at the draw, never written into a
// shared program object. These are the only kinds a user uniform has (Shader.set_uniform,
// UniformCollection: floats and 2-4 tuples; Python ints are floats there). The one sampler is
// not a Uniform: the device binds the draw's texture (DrawCmd::texture, unit 0) to the
// dialect's sampler itself (mcrf_texture, render/ShaderDialect.h).
struct Uniform {
    std::uint32_t name = 0;
    std::uint8_t count = 0;
    float v[4] = {0.f, 0.f, 0.f, 0.f};
};
// A run of uniforms in the current frame's arena (RenderContext::uniforms).
struct UniformSpan { std::uint32_t first = 0, count = 0; };

// Immutable per-draw state (shaped like a pipeline state object). A null shader draws with the
// device's own (vertex colour times texture).
struct Pipeline {
    ShaderHandle shader;
    Blend blend = Blend::Alpha;
};

struct DrawCmd {
    std::uint32_t first_vertex = 0, vertex_count = 0;   // a triangle list in Frame::vertices
    TextureHandle texture;                               // null: untextured (vertex colour only)
    Pipeline pipeline;
    UniformSpan uniforms;                                // empty unless pipeline.shader
    Affine2D transform;
    std::optional<mcrf::IntRect> scissor;                // target pixels; reserved, unused in #755
    // Draw the list as given (RenderContext::drawList). Without it a device may draw one quad
    // (6 vertices: the two triangles of a 4-vertex strip) as that strip, as SFML drew a
    // sprite; text glyph quads are drawn as lists, as sf::Text drew them (S7).
    bool as_list = false;
};

// Orthographic: `world` maps onto `viewport_px` of the target (as sf::View's centre/size and
// viewport, the viewport in pixels instead of fractions).
// The pixel rectangle is rounded as SFML's RenderTarget::getViewport rounds a fractional one
// (ViewMapping.h maps window pixels through the same rectangle).
struct View {
    mcrf::FloatRect world;
    mcrf::IntRect viewport_px;

    // One world unit per pixel over the whole of a target of `size` (a render target's
    // default view, what sf::RenderTarget::getDefaultView() was).
    static View pixels(mcrf::Vector2u size) {
        return {mcrf::FloatRect(0.f, 0.f, static_cast<float>(size.x), static_cast<float>(size.y)),
                mcrf::IntRect(0, 0, static_cast<int>(size.x), static_cast<int>(size.y))};
    }
};

struct Pass {
    TextureHandle target;                    // null: the backbuffer (of Frame::surface)
    std::optional<mcrf::Color> clear;        // clear the whole target first, else load
    View view;
    std::uint32_t first_cmd = 0, cmd_count = 0;   // into Frame::cmds
};

// Engine-owned, grow-only, reused each frame.
struct Frame {
    std::vector<Vertex> vertices;
    std::vector<Uniform> uniforms;
    std::vector<DrawCmd> cmds;
    std::vector<Pass> passes;   // POST-ORDER: a pass precedes every pass that samples its target
    SurfaceId surface;          // whose backbuffer a pass with a null target draws into (#731 B6)
    void clear() { vertices.clear(); uniforms.clear(); cmds.clear(); passes.clear(); }
};

// Readback returns mcrf::Image (render/Image.h): RGBA8, rows top to bottom, origin top-left.
using mcrf::Image;

// What this build's device can do.
struct Caps {
    bool rasterizer = false;
    bool render_targets = false;
    bool readback = false;
    bool shaders = false;
    bool native_gl = false;
    unsigned max_texture_size = 0;
    // The fragment-source convention createShader() accepts, a name only (not readable from
    // Python): "mcrf-glsl-1" (kShaderDialect, render/ShaderDialect.h, #731) on every device that
    // has shaders: the common subset of GLSL 3.30 and GLSL ES 3.00, reading mcrf_texture,
    // mcrf_uv and mcrf_color and writing mcrf_out, which the device's prologue declares.
    // "" on a device without shaders (the null device).
    const char* shader_dialect = "";
    // #732 S1: what draws (mcrfpy.capabilities.renderer): the GL context's description, "OpenGL
    // 3.3 core (<GL_VERSION>, <GL_RENDERER>)" or "OpenGL ES 3.0 (...)"; "" with no rasterizer.
    std::string renderer;
};

} // namespace mcrf::render
