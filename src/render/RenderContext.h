#pragma once
// #755: the engine side of the render interface (plan-755 §2.3). One per window (#731 B6: per
// surface, RenderDevice::createSurface), owned by the window (GameEngine::renderContext());
// every UIDrawable::render(offset, RenderContext&) receives it.
//
// MODE: DEFERRED (S8). Draws are recorded into a render::Frame (vertices copied into its
// arena, uniforms snapshotted into it, one DrawCmd each) and the device executes the frame at
// RenderDevice::submit(), when the OUTERMOST pass closes (or earlier, at flush()). See
// RECORDING below for the order and the hazards; until then a recorded draw has not happened.
//
// PASSES (S5). Draws go to the target of the innermost open pass. A pass is a scope:
//
//     { auto pass = ctx.beginPass(cache, mcrf::Color::Transparent, View::pixels(cache.size()));
//       child->render(childrenOffset(), ctx); }          // the cache is complete here
//     sprite.draw(ctx, cache.handle(), placed, premultiplied);   // back in the outer pass
//
// A pass names its target (a render::Target, or the backbuffer), an optional clear of the
// whole target, and a View; when it closes, the outer pass continues with its own view.
// Root entry points open the bottom pass:
//   - the frame: GameEngine::drawCurrentScene() opens one on the backbuffer, a capture target
//     or a transition snapshot (cleared black, in the game view); then the transition blit,
//     the profiler and the engine overlay open their own on the backbuffer;
//   - Python-driven renders outside a frame (Sprite(snapshot=), the test hooks): a pass on
//     their own target, on the engine's context.
// Caches (Frame cache_subtree / clip_children / shader texture, the opacity group, GridView's
// raster, grid chunks, shader intermediates) open a nested pass on their target. Passes close
// in LIFO order (one that closes out of order is a logic error: the engine aborts with a
// message rather than draw into the wrong target), so a render inside a render (a snapshot
// taken by a callback) just nests. Drawing with no pass open throws: there is no default
// target to fall back to.
//
// RECORDING (S8). The scopes become Frame::passes, which never nest: a pass's draws are a run
// of Frame::cmds, and a scope that has others opened inside it is SPLIT into segments. When a
// scope opens, the segment of the scope it opens in is closed (appended, if it has draws or
// a clear still to do); when it closes, its own segment is appended and the outer scope
// resumes in a new segment (no clear, its own view). So passes are appended in exactly the
// order immediate mode executed their draws, which makes the frame post-order (a pass comes
// before every pass that samples its target) and every order-dependent case behave as it did:
// a target drawn twice in a frame with a sample in between, a view pushed on the same target,
// a pass that re-enters an outer one's target. What can still go wrong between recording and
// submitting is a change made outside the stream, and each is handled:
//   - a texture/shader/target released while a recorded command names it is kept alive until
//     the submit (RECORDED USES below, collectReleased after submit);
//   - an upload into a texture a recorded command samples is a bug (debug builds abort); the
//     glyph cache writes a new page texture instead (GlyphCache::texture);
//   - a readback reads only submitted pixels: read() flushes first (debug builds abort a
//     device read of a target with a recorded, unsubmitted pass);
//   - native GL (3D) runs at once, so runNative() flushes first: whatever it samples is drawn,
//     and its output exists before the draws recorded after it (its composite) execute;
//   - uniform snapshots are offsets into the frame's arena, resolved by the device at submit,
//     and the arena is cleared only after the outermost pass has been submitted.
// Recording happens on the device thread only (debug builds abort otherwise).
//
// RECORDED USES (#755 S8; #731 B6: per context). Each context notes, as it records, every
// texture and shader a command names and every target a pass writes (a surface's backbuffer
// by its SurfaceId), and forgets them when it has submitted. A texture, target or shader
// released on the device thread while ANY live context names it is queued, and
// collectReleased() destroys it once none does (render/Texture.h); so one context's submit
// never frees what another context has recorded and not yet submitted. Uploading into a
// texture any context has recorded a use of is a bug (assertNotRecorded, called by devices;
// the glyph cache writes a new page instead, asking recordedUse()); reading a target or a
// surface any context has an unsubmitted pass on reads stale pixels (assertNoRecordedWrite;
// read() submits this context first).
//
// TRANSIENT TARGETS. transient(size) lends a render target for the rest of the frame (until
// the outermost pass closes, after its submit): every use gets its own, so a later use never
// overwrites one whose composite has been recorded but not yet executed. Released targets are
// pooled and reused by size; one left unused for a while is destroyed (after the submit).
//
// THE TRANSFORM STACK (S4). Every draw through the context -- draw(), drawList(),
// drawSmallStrip() and drawTexture() -- is transformed by transform(). A pass starts its own
// stack at identity (a transform never crosses into another target) and must leave it as it
// found it. Leaf geometry (a shape, an arc, a sprite, a text's quads) pushes its own placement.
// #812: render(offset, ctx) draws in its parent's space, ctx.transform() * translate(offset). A
// container whose placement is a pure translation adds it to its children's offset; one with
// a linear part (rotation, scale) pushes translate(offset) * localToParent() around its
// children's render() calls (UIDrawable::enterChildSpace). A container that opens a pass to
// draw parent-space content (the Frame's opacity group) carries transform() into that pass.
//
// TEXT (S7) is engine geometry like any other: render::text::TextLayout lays it out on the
// CPU and draws its glyph quads with drawList() from its font's page texture.

#include "render/RenderTypes.h"
#include "render/Texture.h"

#include <cstddef>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <vector>

namespace mcrf::render {

class RenderDevice;

struct Stats {
    std::uint32_t draws = 0;      // draw commands recorded (each reaches the device)
    std::uint32_t vertices = 0;
    std::uint32_t passes = 0;     // passes opened (views pushed included)
};

class RenderContext {
public:
    // Draws on `device`; its backbuffer passes are `surface`'s (made by the caller, which
    // destroys it after the context).
    RenderContext(RenderDevice& device, SurfaceId surface);
    ~RenderContext();
    RenderContext(const RenderContext&) = delete;
    RenderContext& operator=(const RenderContext&) = delete;

    // ---- Drawing -------------------------------------------------------------------------
    // A triangle list (strips are converted by geometry helpers), under the current transform
    // stack. A null texture draws vertex colour only. Recorded: the vertices are copied, so the
    // caller's buffer may change at once; the texture and shader must be live handles.
    void draw(const Vertex* vertices, std::size_t count, TextureHandle texture = {},
              Pipeline pipeline = {}, UniformSpan uniforms = {});
    void draw(const std::vector<Vertex>& v, TextureHandle texture = {}, Pipeline pipeline = {},
              UniformSpan uniforms = {}) {
        draw(v.data(), v.size(), texture, pipeline, uniforms);
    }
    // The same, drawn as the list given: a device never turns a 6-vertex quad into a strip
    // (DrawCmd::as_list). Text uses it: sf::Text drew every glyph array through the GPU
    // transform, a one-glyph text included.
    void drawList(const Vertex* vertices, std::size_t count, TextureHandle texture = {},
                  Pipeline pipeline = {}, UniformSpan uniforms = {});
    // `src_px` of `texture` (texels) onto `dst` (current coordinates), modulated by `color`.
    void drawTexture(TextureHandle texture, mcrf::FloatRect src_px, mcrf::FloatRect dst,
                     mcrf::Color color, Blend blend);
    // A draw of four vertices or fewer as SFML makes it (render::Sprite, a quad): `strip`, a
    // triangle strip of n <= 4 vertices, is transformed ON THE CPU by transform() * t and drawn
    // untransformed. sf::RenderTarget does exactly that for draws of 4 vertices or fewer (its
    // vertex cache), so a quad drawn here has sf::Sprite's pixels to the last bit; a quad
    // given to draw() would be transformed by the GPU instead.
    void drawSmallStrip(const Vertex* strip, std::size_t n, const Affine2D& t,
                        TextureHandle texture = {}, Pipeline pipeline = {}, UniformSpan uniforms = {});
    // Snapshot uniform values for one or more later draws with a shader (S6): copied into the
    // frame's arena, so the caller's values may change or go at once. Valid until the outermost
    // pass closes (the end of the frame or of the off-frame render that opened it). The device
    // applies a draw's span in order (a later value of a name wins) at that draw, never between
    // draws; the draw's texture is bound to the dialect's sampler by the device, not here.
    UniformSpan uniforms(std::initializer_list<Uniform> values);
    UniformSpan uniforms(const Uniform* values, std::size_t count);
    UniformSpan uniforms(const std::vector<Uniform>& values) { return uniforms(values.data(), values.size()); }

    // ---- Transform -----------------------------------------------------------------------
    class TransformScope {
    public:
        TransformScope(TransformScope&& o) noexcept : ctx_(o.ctx_), depth_(o.depth_) { o.ctx_ = nullptr; }
        TransformScope(const TransformScope&) = delete;
        TransformScope& operator=(const TransformScope&) = delete;
        TransformScope& operator=(TransformScope&&) = delete;
        ~TransformScope();
    private:
        friend class RenderContext;
        TransformScope(RenderContext* c, std::size_t depth) : ctx_(c), depth_(depth) {}
        RenderContext* ctx_;
        std::size_t depth_;
    };
    // Later draws are transformed by current * t, until the scope closes.
    [[nodiscard]] TransformScope push(const Affine2D& t);
    const Affine2D& transform() const;

    // ---- Passes (see the note above) -----------------------------------------------------
    class PassScope {
    public:
        PassScope(PassScope&& o) noexcept : ctx_(o.ctx_), depth_(o.depth_) { o.ctx_ = nullptr; }
        PassScope(const PassScope&) = delete;
        PassScope& operator=(const PassScope&) = delete;
        PassScope& operator=(PassScope&&) = delete;
        ~PassScope();
    private:
        friend class RenderContext;
        PassScope(RenderContext* c, std::size_t depth) : ctx_(c), depth_(depth) {}
        RenderContext* ctx_;
        std::size_t depth_;
    };
    // Draws go to `target` in `view` until the scope closes; `clear` clears the whole target
    // first, else its contents are kept. The target must stay alive until the scope closes.
    [[nodiscard]] PassScope beginPass(const Target& target, std::optional<mcrf::Color> clear,
                                      const View& view);
    // The same on this context's surface's backbuffer (its window, or the offscreen buffer).
    [[nodiscard]] PassScope beginBackbufferPass(std::optional<mcrf::Color> clear, const View& view);
    // The current pass's target, drawn in another view until the scope closes (the opacity
    // group's composite, in pixels, inside a pass in the game view).
    [[nodiscard]] PassScope pushView(const View& view);
    bool hasTarget() const { return !passes_.empty(); }
    // The current pass's target size and view. Throw std::logic_error with no pass open.
    mcrf::Vector2u targetSize() const;
    const View& view() const;

    // A render target of `size` for the rest of the frame (see TRANSIENT TARGETS). Contents
    // are undefined: open its pass with a clear. Needs a pass open (that is what ends the
    // frame's loan); throws DeviceError when one cannot be made.
    Target& transient(mcrf::Vector2u size);

    // Run raw GL (3D) at once, on the current target's context with the backend's state saved
    // and restored (#583). Submits what has been recorded first (flush()), so the native work
    // sees every earlier draw done and the draws recorded after it see its output. Needs
    // caps().native_gl.
    void runNative(const std::function<void()>& gl_work);

    // Submit everything recorded so far now, open passes included (their segments end here and
    // they resume in new ones). For readback, snapshots and native GL. A no-op with nothing
    // recorded.
    void flush();
    // flush(), then the device's readback of `region` of `target` (a render target or texture;
    // null: the backbuffer, whole). Throws DeviceError as RenderDevice::read does.
    Image read(TextureHandle target, mcrf::IntRect region);

    RenderDevice& device() { return device_; }
    SurfaceId surface() const { return surface_; }

    // ---- Recorded uses (see the note above) ----------------------------------------------
    // This context has recorded, and not yet submitted, a command that samples `h` / a pass
    // that draws into `h`.
    bool hasRecordedUse(TextureHandle h) const;
    bool hasRecordedWrite(TextureHandle h) const;
    // Some live context has (for objects every window shares: glyph pages, a device's checks).
    static bool recordedUse(TextureHandle h);
    static bool recordedUse(ShaderHandle h);
    static bool recordedWrite(TextureHandle h);
    static bool recordedWrite(SurfaceId s);
    // Debug builds: abort naming `what` when some context has a recorded use of `h` (an upload
    // into it), or an unsubmitted pass on `h` or on surface `s` (a readback of it). Release
    // builds: nothing. Called by devices.
    static void assertNotRecorded(TextureHandle h, const char* what);
    static void assertNoRecordedWrite(TextureHandle h, const char* what);
    static void assertNoRecordedWrite(SurfaceId s, const char* what);
    Stats stats() const { return stats_; }
    void resetStats() { stats_ = {}; }
    // Targets in the transient pool, lent or free (tests and diagnostics).
    std::size_t transientPoolSize() const { return pool_.size(); }

private:
    struct PassState {
        TextureHandle target;      // null: the backbuffer
        mcrf::Vector2u size;
        View view;
        bool own = true;           // false: a pushView() on the outer pass's target
        std::optional<mcrf::Color> clear;   // still to do: the first segment carries it
        std::uint32_t first_cmd = 0;        // where the current segment starts in frame_.cmds
    };
    struct Transient {
        Target target;
        bool lent = false;
        unsigned idle = 0;         // outermost passes closed since it was last lent
    };
    PassScope open(TextureHandle target, mcrf::Vector2u size, const std::optional<mcrf::Color>& clear,
                   const View& view, bool own);
    void closePass(std::size_t depth);
    void popTransform(std::size_t depth);
    void drawCmd(const Vertex* vertices, std::size_t count, TextureHandle texture, Pipeline pipeline,
                 UniformSpan uniforms, bool as_list);
    void requireTarget() const;   // throws std::logic_error when no pass is open
    void endSegment(PassState& p);   // append p's current segment to frame_.passes
    void submit();                // frame_ to the device; vertices, commands and passes reset
    void endOfFrame();            // the outermost pass closed (and was submitted)
    void noteTexture(TextureHandle t);
    void noteShader(ShaderHandle s);
    // Recorded uses: noted as commands and passes are recorded, forgotten at submit().
    void noteRecordedUse(TextureHandle h) { detail::noteUse(uses_, h); }
    void noteRecordedUse(ShaderHandle h) { detail::noteUse(uses_, h); }
    void noteRecordedWrite(TextureHandle target);   // null: this context's surface
    void noteSubmitted() { detail::clearUses(uses_); }

    RenderDevice& device_;
    SurfaceId surface_;
    detail::RecordedUses uses_;                       // listed by the registry while alive
    std::vector<PassState> passes_;
    std::vector<std::size_t> pass_base_;              // transforms_.size() as each pass opened
    std::vector<Affine2D> transforms_{Affine2D{}};   // [0] is identity, never popped; each
                                                      // pass pushes its own identity
    Frame frame_;                                     // what has been recorded and not submitted;
                                                      // frame_.uniforms is the snapshot arena,
                                                      // cleared when the outermost pass closes
    TextureHandle noted_texture_;                     // the last noted (noteRecordedUse) since
    ShaderHandle noted_shader_;                       // the last submit, to note each run once
    std::vector<Vertex> quad_;                        // drawTexture's / drawSmallStrip's scratch
    std::vector<std::unique_ptr<Transient>> pool_;    // stable addresses: transient() lends references
    Stats stats_;
};

} // namespace mcrf::render
