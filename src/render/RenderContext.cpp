#include "render/RenderContext.h"
#include "render/RenderDevice.h"
#include "render/Geometry.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace mcrf::render {

namespace {
[[noreturn]] void scopeOrderBroken(const char* what) {
    std::fprintf(stderr, "mcrogueface: internal error: RenderContext %s closed out of order\n", what);
    std::abort();
}
// A transient target that no outermost pass has lent for this many closes is destroyed. A
// frame closes about three (the scene, the profiler, the overlay), so about 80 frames.
constexpr unsigned kTransientIdleLimit = 240;
} // namespace

RenderContext::~RenderContext() = default;

void RenderContext::draw(const Vertex* vertices, std::size_t count, TextureHandle texture,
                         Pipeline pipeline, UniformSpan uniforms) {
    if (count == 0) return;
    if (uniforms.count && std::size_t(uniforms.first) + uniforms.count > uniforms_.size())
        throw std::logic_error("RenderContext::draw: uniform span outside this frame's snapshots");
    DrawCmd cmd;
    cmd.vertex_count = static_cast<std::uint32_t>(count);
    cmd.texture = texture;
    cmd.pipeline = pipeline;
    cmd.uniforms = uniforms;
    cmd.transform = transforms_.back();
    // Immediate: the device draws from the caller's vertices; nothing is copied.
    requireTarget();
    device_.drawImmediate(passes_.back().target, cmd, vertices,
                          uniforms.count ? uniforms_.data() + uniforms.first : nullptr);
    stats_.draws++;
    stats_.vertices += cmd.vertex_count;
}

void RenderContext::drawTexture(TextureHandle texture, mcrf::FloatRect src, mcrf::FloatRect dst,
                                mcrf::Color color, Blend blend) {
    const float l = dst.left, t = dst.top, r = dst.left + dst.width, b = dst.top + dst.height;
    const float u0 = src.left, v0 = src.top, u1 = src.left + src.width, v1 = src.top + src.height;
    quad_.assign({
        {{l, t}, color, {u0, v0}}, {{r, t}, color, {u1, v0}}, {{l, b}, color, {u0, v1}},
        {{l, b}, color, {u0, v1}}, {{r, t}, color, {u1, v0}}, {{r, b}, color, {u1, v1}},
    });
    Pipeline p;
    p.blend = blend;
    draw(quad_.data(), quad_.size(), texture, p);
}

void RenderContext::drawSmallStrip(const Vertex* strip, std::size_t n, const Affine2D& t,
                                    TextureHandle texture, Pipeline pipeline, UniformSpan uniforms) {
    if (n > 4) throw std::logic_error("RenderContext::drawSmallStrip: more than 4 vertices");
    if (uniforms.count && std::size_t(uniforms.first) + uniforms.count > uniforms_.size())
        throw std::logic_error("RenderContext::drawSmallStrip: uniform span outside this frame's snapshots");
    if (n < 3) return;
    // sf::RenderTarget::draw, vertexCount <= 4: each position through states.transform
    // (sf::Transform::transformPoint, which is Affine2D::apply), the rest copied.
    const Affine2D full = transforms_.back() * t;
    Vertex placed[4];
    for (std::size_t i = 0; i < n; ++i) {
        placed[i] = strip[i];
        placed[i].pos = full.apply(strip[i].pos);
    }
    quad_.clear();
    geom::stripToList(placed, n, quad_);
    DrawCmd cmd;   // transform: identity, as SFML's vertex cache loads it
    cmd.vertex_count = static_cast<std::uint32_t>(quad_.size());
    cmd.texture = texture;
    cmd.pipeline = pipeline;
    cmd.uniforms = uniforms;
    requireTarget();
    device_.drawImmediate(passes_.back().target, cmd, quad_.data(),
                          uniforms.count ? uniforms_.data() + uniforms.first : nullptr);
    stats_.draws++;
    stats_.vertices += cmd.vertex_count;
}

void RenderContext::drawLegacy(const sf::Drawable& drawable, const Affine2D& t, Blend blend) {
    requireTarget();
    device_.drawLegacyDrawable(passes_.back().target, drawable, transforms_.back() * t, blend);
    stats_.draws++;
}

UniformSpan RenderContext::uniforms(std::initializer_list<Uniform> values) {
    return uniforms(values.begin(), values.size());
}

UniformSpan RenderContext::uniforms(const Uniform* values, std::size_t count) {
    if (passes_.empty())
        throw std::logic_error("RenderContext::uniforms: no pass is open");
    UniformSpan span{static_cast<std::uint32_t>(uniforms_.size()), static_cast<std::uint32_t>(count)};
    uniforms_.insert(uniforms_.end(), values, values + count);
    return span;
}

RenderContext::TransformScope RenderContext::push(const Affine2D& t) {
    transforms_.push_back(transforms_.back() * t);
    return TransformScope(this, transforms_.size());
}

const Affine2D& RenderContext::transform() const { return transforms_.back(); }

RenderContext::TransformScope::~TransformScope() {
    if (ctx_) ctx_->popTransform(depth_);
}

void RenderContext::popTransform(std::size_t depth) {
    if (depth != transforms_.size() || depth < 2 || (!pass_base_.empty() && depth <= pass_base_.back()))
        scopeOrderBroken("transform scope");
    transforms_.pop_back();
}

// ---- Passes -------------------------------------------------------------------------------

RenderContext::PassScope RenderContext::open(TextureHandle target, mcrf::Vector2u size,
                                             const std::optional<mcrf::Color>& clear,
                                             const View& view, bool own) {
    if (own)
        device_.beginPassImmediate(target, clear, view);
    else
        device_.setViewImmediate(target, view);
    passes_.push_back({target, size, view, own});
    transforms_.push_back(Affine2D{});   // a pass starts at identity
    pass_base_.push_back(transforms_.size());
    stats_.passes++;
    return PassScope(this, passes_.size());
}

RenderContext::PassScope RenderContext::beginPass(const Target& target, std::optional<mcrf::Color> clear,
                                                  const View& view) {
    if (!target) throw std::logic_error("RenderContext::beginPass: the target has no texture");
    return open(target.handle(), target.size(), clear, view, true);
}

RenderContext::PassScope RenderContext::beginBackbufferPass(std::optional<mcrf::Color> clear,
                                                            const View& view) {
    return open(TextureHandle{}, device_.backbufferSize(), clear, view, true);
}

RenderContext::PassScope RenderContext::pushView(const View& view) {
    requireTarget();
    const PassState& cur = passes_.back();
    return open(cur.target, cur.size, std::nullopt, view, false);
}

RenderContext::PassScope::~PassScope() {
    if (ctx_) ctx_->closePass(depth_);
}

void RenderContext::closePass(std::size_t depth) {
    if (depth != passes_.size() || depth == 0) scopeOrderBroken("pass scope");
    if (transforms_.size() != pass_base_.back()) scopeOrderBroken("transform scope (inside a pass)");
    const PassState closing = passes_.back();
    passes_.pop_back();
    pass_base_.pop_back();
    transforms_.pop_back();
    if (closing.own) device_.endPassImmediate(closing.target);
    // The outer pass continues in its own view. A pass on another target leaves the outer
    // target's view alone; one on the same target (a pushView, or a re-entered target) set its
    // own, which is put back.
    if (!passes_.empty() && passes_.back().target == closing.target)
        device_.setViewImmediate(passes_.back().target, passes_.back().view);
    if (passes_.empty()) endOfFrame();
}

void RenderContext::endOfFrame() {
    uniforms_.clear();   // the frame's snapshots end
    // Transients go back to the pool; ones unused for a while are destroyed.
    for (auto& t : pool_) {
        if (t->lent) { t->lent = false; t->idle = 0; }
        else ++t->idle;
    }
    pool_.erase(std::remove_if(pool_.begin(), pool_.end(),
                               [](const std::unique_ptr<Transient>& t) { return t->idle > kTransientIdleLimit; }),
                pool_.end());
}

Target& RenderContext::transient(mcrf::Vector2u size) {
    if (passes_.empty())
        throw std::logic_error("RenderContext::transient: no pass is open (the outermost pass ends the loan)");
    for (auto& t : pool_) {
        if (!t->lent && t->target.size() == size) {
            t->lent = true;
            return t->target;
        }
    }
    auto t = std::make_unique<Transient>();
    t->target = Target::create(size);   // throws DeviceError
    t->lent = true;
    pool_.push_back(std::move(t));
    return pool_.back()->target;
}

mcrf::Vector2u RenderContext::targetSize() const {
    requireTarget();
    return passes_.back().size;
}

const View& RenderContext::view() const {
    requireTarget();
    return passes_.back().view;
}

void RenderContext::requireTarget() const {
    if (passes_.empty())
        throw std::logic_error("RenderContext: drawing with no pass open "
                               "(open one with beginPass() at the render's entry point)");
}

sf::RenderTarget& RenderContext::legacyTarget() const {
    requireTarget();
    if (transforms_.size() != pass_base_.back())
        throw std::logic_error("RenderContext::legacyTarget: a transform is pushed, and the raw "
                               "target would ignore it (draw through the context instead)");
    return device_.legacyTarget(passes_.back().target);
}

void RenderContext::runNative(const std::function<void()>& gl_work) {
    if (!device_.caps().native_gl)
        throw DeviceError("RenderContext::runNative: this device has no native GL");
    requireTarget();
    device_.runNativeImmediate(passes_.back().target, gl_work);
}

} // namespace mcrf::render
