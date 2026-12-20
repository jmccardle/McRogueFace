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

#include "render/RenderTypes.h"

#include <cstddef>
#include <functional>
#include <initializer_list>
#include <vector>

namespace sf { class RenderTarget; }   // the migration hatch; gone by S7/S8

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
    // The target the innermost open scope names. Throws std::logic_error when none is open.
    sf::RenderTarget& legacyTarget() const;
    bool hasTarget() const { return !targets_.empty(); }

    // Run raw GL (3D) on the current target's context with the backend's state saved and
    // restored (#583). Needs caps().native_gl.
    void runNative(const std::function<void()>& gl_work);

    RenderDevice& device() { return device_; }
    Stats stats() const { return stats_; }
    void resetStats() { stats_ = {}; }

private:
    void popTarget(std::size_t depth);
    void popTransform(std::size_t depth);

    RenderDevice& device_;
    std::vector<sf::RenderTarget*> targets_;
    std::vector<Affine2D> transforms_{Affine2D{}};   // [0] is identity, never popped
    std::vector<Uniform> uniforms_;                   // cleared when the outermost scope closes
    std::vector<Vertex> quad_;                        // drawTexture's scratch
    Stats stats_;
};

} // namespace mcrf::render
