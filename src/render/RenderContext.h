#pragma once
// #755: the engine side of the render interface (plan-755 §2.3). One per window, owned by
// GameEngine (renderContext()); every UIDrawable::render(offset, RenderContext&) receives it.
//
// MODE: IMMEDIATE (S1-S7). Every draw() executes on the device at once, so it interleaves
// correctly with the drawables that still draw with SFML through legacyTarget(). S8 makes it
// deferred: passes recorded, submitted post-order at frame end.
//
// HOW A CONTEXT REACHES A TARGET (the nested-target design while targets are still SFML
// objects). The context keeps a stack of targets; legacyTarget() and every immediate draw use
// the top. A target is pushed by a scope and popped when the scope closes:
//
//     { auto pass = ctx.legacyPass(*render_texture);   // children now draw into the cache
//       child->render(childrenOffset(), ctx); }          // back to the outer target here
//
// Root entry points open the bottom scope on the target they draw into:
//   - the frame: GameEngine::drawCurrentScene() (doFrame, renderScene, a transition's two
//     snapshots) opens one on getRenderTarget(), which captureFrame() has pointed at its
//     offscreen texture for a screenshot; the transition blit, the profiler and the engine
//     overlay open theirs on the window target in doFrame();
//   - caches (Frame cache_subtree / clip_children / shader texture, the opacity group,
//     GridView's texture): a scope on the cache texture around the children's render;
//   - Python-driven renders outside a frame (Sprite(snapshot=), the test hooks): a scope on
//     their own texture, on the engine's context.
// Scopes nest freely and close in LIFO order (one that closes out of order is a logic error:
// the engine aborts with a message rather than draw into the wrong target), so a render inside a render (a snapshot taken by a callback) just pushes.
// legacyTarget() with no scope open throws: there is no default target to fall back to.
// S5 replaces legacyPass(sf::RenderTarget&) with beginPass(Target, clear, View) of the same
// shape, so call sites only change their argument.
//
// THE TRANSFORM STACK (S4). Every draw through the context -- draw(), drawSprite(),
// drawTexture() and the hatch drawLegacy() -- is transformed by transform(). A target scope
// starts its own stack at identity (a transform never crosses into another target) and must
// leave it as it found it. Transforms are pushed around leaf geometry only (a shape, an arc, a
// sprite), never around a drawable's render(); and the raw target that legacyTarget() returns
// knows nothing of the stack, so legacyTarget() throws while a transform is pushed in the
// current scope. That is the guarantee that nothing drawn on the raw target (text until S7,
// views and clears until S5) can be misplaced by a transform it ignores.

#include "render/RenderTypes.h"

#include <cstddef>
#include <functional>
#include <initializer_list>
#include <vector>

namespace sf { class RenderTarget; class Drawable; class Shader; }   // the migration hatch; gone by S7/S8

namespace mcrf::render {

class RenderDevice;

struct Stats {
    std::uint32_t draws = 0;      // draw() calls that reached the device
    std::uint32_t vertices = 0;
};

class RenderContext {
public:
    explicit RenderContext(RenderDevice& device) : device_(device) {}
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
                        TextureHandle texture = {}, Pipeline pipeline = {});
    // Snapshot uniform values for one or more later draws. Valid until the outermost scope
    // closes (the end of the frame or of the off-frame render that opened it).
    UniformSpan uniforms(std::initializer_list<Uniform> values);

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

    // ---- Targets (migration hatch, see the note above) -----------------------------------
    class LegacyPass {
    public:
        LegacyPass(LegacyPass&& o) noexcept : ctx_(o.ctx_), depth_(o.depth_) { o.ctx_ = nullptr; }
        LegacyPass(const LegacyPass&) = delete;
        LegacyPass& operator=(const LegacyPass&) = delete;
        LegacyPass& operator=(LegacyPass&&) = delete;
        ~LegacyPass();
    private:
        friend class RenderContext;
        LegacyPass(RenderContext* c, std::size_t depth) : ctx_(c), depth_(depth) {}
        RenderContext* ctx_;
        std::size_t depth_;
    };
    // Draws go to `target` until the scope closes. The target's view and contents are the
    // caller's, as before: the scope neither clears nor sets a view.
    [[nodiscard]] LegacyPass legacyPass(sf::RenderTarget& target);
    // The target the innermost open scope names. Throws std::logic_error when none is open,
    // and while a transform is pushed in that scope (the raw target ignores the stack).
    sf::RenderTarget& legacyTarget() const;
    bool hasTarget() const { return !targets_.empty(); }
    // Draw an SFML drawable (text until S7, render-texture sprites until S5) on the current
    // target under transform() * t, with `blend` and an optional SFML shader (until S6).
    void drawLegacy(const sf::Drawable& drawable, const Affine2D& t = {}, Blend blend = Blend::Alpha,
                    const sf::Shader* shader = nullptr);

    // Run raw GL (3D) on the current target's context with the backend's state saved and
    // restored (#583). Needs caps().native_gl.
    void runNative(const std::function<void()>& gl_work);

    RenderDevice& device() { return device_; }
    Stats stats() const { return stats_; }
    void resetStats() { stats_ = {}; }

private:
    void popTarget(std::size_t depth);
    void popTransform(std::size_t depth);
    void requireTarget() const;   // throws std::logic_error when no target scope is open

    RenderDevice& device_;
    std::vector<sf::RenderTarget*> targets_;
    std::vector<std::size_t> pass_base_;              // transforms_.size() as each scope opened
    std::vector<Affine2D> transforms_{Affine2D{}};   // [0] is identity, never popped; each
                                                      // target scope pushes its own identity
    std::vector<Uniform> uniforms_;                   // cleared when the outermost scope closes
    std::vector<Vertex> quad_;                        // drawTexture's / drawSmallStrip's scratch
    Stats stats_;
};

} // namespace mcrf::render
