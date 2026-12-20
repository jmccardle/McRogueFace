#pragma once
// #755: the engine side of the render interface (plan-755 §2.3). One per window, owned by
// GameEngine (renderContext()); every UIDrawable::render(offset, RenderContext&) receives it.
//
// MODE: IMMEDIATE (S1-S7). Every draw() executes on the device at once, so it interleaves
// correctly with the text that still draws with SFML through legacyTarget() / drawLegacy().
// S8 makes it deferred: passes recorded, submitted post-order at frame end.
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
// target to fall back to. S8 records the same scopes as Frame::passes, appended when they
// close: post-order (dependencies first) by construction.
//
// TRANSIENT TARGETS. transient(size) lends a render target for the rest of the frame (until
// the outermost pass closes): every use gets its own, so a later use never overwrites one
// whose composite has been recorded but not yet executed (the deferred-ordering hazard S8
// would otherwise hit). Released targets are pooled and reused by size; one left unused for
// a while is destroyed.
//
// THE TRANSFORM STACK (S4). Every draw through the context -- draw(), drawSmallStrip(),
// drawTexture() and the text hatch drawLegacy() -- is transformed by transform(). A pass
// starts its own stack at identity (a transform never crosses into another target) and must
// leave it as it found it. Transforms are pushed around leaf geometry only (a shape, an arc, a
// sprite), never around a drawable's render(); and the raw target that legacyTarget() returns
// knows nothing of the stack, so legacyTarget() throws while a transform is pushed in the
// current pass. That is the guarantee that nothing drawn on the raw target (text until S7)
// can be misplaced by a transform it ignores.

#include "render/RenderTypes.h"
#include "render/Texture.h"

#include <cstddef>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <vector>

namespace sf { class RenderTarget; class Drawable; }   // the text hatch; gone by S7

namespace mcrf::render {

class RenderDevice;

struct Stats {
    std::uint32_t draws = 0;      // draws that reached the device
    std::uint32_t vertices = 0;
    std::uint32_t passes = 0;     // passes opened (views pushed included)
};

class RenderContext {
public:
    explicit RenderContext(RenderDevice& device) : device_(device) {}
    ~RenderContext();
    RenderContext(const RenderContext&) = delete;
    RenderContext& operator=(const RenderContext&) = delete;

    // ---- Drawing -------------------------------------------------------------------------
    // A triangle list (strips are converted by geometry helpers), under the current transform
    // stack. A null texture draws vertex colour only. Immediate: executed before returning.
    void draw(const Vertex* vertices, std::size_t count, TextureHandle texture = {},
              Pipeline pipeline = {}, UniformSpan uniforms = {});
    void draw(const std::vector<Vertex>& v, TextureHandle texture = {}, Pipeline pipeline = {},
              UniformSpan uniforms = {}) {
        draw(v.data(), v.size(), texture, pipeline, uniforms);
    }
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
    // The same on the device's backbuffer (the window, or the headless offscreen buffer).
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

    // ---- Migration hatch for text (until S7) ---------------------------------------------
    // The backend target the innermost pass names, in that pass's view. Throws
    // std::logic_error when none is open, and while a transform is pushed in that pass (the
    // raw target ignores the stack).
    sf::RenderTarget& legacyTarget() const;
    // Draw an SFML drawable (text) on the current target under transform() * t, with `blend`.
    void drawLegacy(const sf::Drawable& drawable, const Affine2D& t = {}, Blend blend = Blend::Alpha);

    // Run raw GL (3D) on the current target's context with the backend's state saved and
    // restored (#583). Needs caps().native_gl.
    void runNative(const std::function<void()>& gl_work);

    RenderDevice& device() { return device_; }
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
    void requireTarget() const;   // throws std::logic_error when no pass is open
    void endOfFrame();            // the outermost pass closed

    RenderDevice& device_;
    std::vector<PassState> passes_;
    std::vector<std::size_t> pass_base_;              // transforms_.size() as each pass opened
    std::vector<Affine2D> transforms_{Affine2D{}};   // [0] is identity, never popped; each
                                                      // pass pushes its own identity
    std::vector<Uniform> uniforms_;                   // cleared when the outermost pass closes
    std::vector<Vertex> quad_;                        // drawTexture's / drawSmallStrip's scratch
    std::vector<std::unique_ptr<Transient>> pool_;    // stable addresses: transient() lends references
    Stats stats_;
};

} // namespace mcrf::render
