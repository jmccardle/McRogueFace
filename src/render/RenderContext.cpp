#include "render/RenderContext.h"
#include "render/RenderDevice.h"
#include "render/Geometry.h"

#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace mcrf::render {

namespace {
[[noreturn]] void scopeOrderBroken(const char* what) {
    std::fprintf(stderr, "mcrogueface: internal error: RenderContext %s closed out of order\n", what);
    std::abort();
}
} // namespace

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
    device_.drawLegacy(*targets_.back(), cmd, vertices,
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
                                    TextureHandle texture, Pipeline pipeline) {
    if (n > 4) throw std::logic_error("RenderContext::drawSmallStrip: more than 4 vertices");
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
    requireTarget();
    device_.drawLegacy(*targets_.back(), cmd, quad_.data(), nullptr);
    stats_.draws++;
    stats_.vertices += cmd.vertex_count;
}

void RenderContext::drawLegacy(const sf::Drawable& drawable, const Affine2D& t, Blend blend,
                               const sf::Shader* shader) {
    requireTarget();
    device_.drawLegacyDrawable(*targets_.back(), drawable, transforms_.back() * t, blend, shader);
    stats_.draws++;
}

UniformSpan RenderContext::uniforms(std::initializer_list<Uniform> values) {
    if (targets_.empty())
        throw std::logic_error("RenderContext::uniforms: no target scope is open");
    UniformSpan span{static_cast<std::uint32_t>(uniforms_.size()),
                     static_cast<std::uint32_t>(values.size())};
    uniforms_.insert(uniforms_.end(), values.begin(), values.end());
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

RenderContext::LegacyPass RenderContext::legacyPass(sf::RenderTarget& target) {
    targets_.push_back(&target);
    transforms_.push_back(Affine2D{});   // a target scope starts at identity
    pass_base_.push_back(transforms_.size());
    return LegacyPass(this, targets_.size());
}

RenderContext::LegacyPass::~LegacyPass() {
    if (ctx_) ctx_->popTarget(depth_);
}

void RenderContext::popTarget(std::size_t depth) {
    if (depth != targets_.size() || depth == 0) scopeOrderBroken("target scope");
    if (transforms_.size() != pass_base_.back()) scopeOrderBroken("transform scope (inside a target scope)");
    targets_.pop_back();
    pass_base_.pop_back();
    transforms_.pop_back();
    if (targets_.empty()) uniforms_.clear();   // the outermost scope: the frame's snapshots end
}

void RenderContext::requireTarget() const {
    if (targets_.empty())
        throw std::logic_error("RenderContext: drawing with no target scope open "
                               "(open one with legacyPass() at the render's entry point)");
}

sf::RenderTarget& RenderContext::legacyTarget() const {
    requireTarget();
    if (transforms_.size() != pass_base_.back())
        throw std::logic_error("RenderContext::legacyTarget: a transform is pushed, and the raw "
                               "target would ignore it (draw through the context instead)");
    return *targets_.back();
}

void RenderContext::runNative(const std::function<void()>& gl_work) {
    if (!device_.caps().native_gl)
        throw DeviceError("RenderContext::runNative: this device has no native GL");
    requireTarget();
    device_.runNativeLegacy(*targets_.back(), gl_work);
}

} // namespace mcrf::render
