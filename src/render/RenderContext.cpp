#include "render/RenderContext.h"
#include "render/RenderDevice.h"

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
    device_.drawLegacy(legacyTarget(), cmd, vertices,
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
    if (depth != transforms_.size() || depth < 2) scopeOrderBroken("transform scope");
    transforms_.pop_back();
}

RenderContext::LegacyPass RenderContext::legacyPass(sf::RenderTarget& target) {
    targets_.push_back(&target);
    return LegacyPass(this, targets_.size());
}

RenderContext::LegacyPass::~LegacyPass() {
    if (ctx_) ctx_->popTarget(depth_);
}

void RenderContext::popTarget(std::size_t depth) {
    if (depth != targets_.size() || depth == 0) scopeOrderBroken("target scope");
    targets_.pop_back();
    if (targets_.empty()) uniforms_.clear();   // the outermost scope: the frame's snapshots end
}

sf::RenderTarget& RenderContext::legacyTarget() const {
    if (targets_.empty())
        throw std::logic_error("RenderContext: drawing with no target scope open "
                               "(open one with legacyPass() at the render's entry point)");
    return *targets_.back();
}

void RenderContext::runNative(const std::function<void()>& gl_work) {
    if (!device_.caps().native_gl)
        throw DeviceError("RenderContext::runNative: this device has no native GL");
    device_.runNativeLegacy(legacyTarget(), gl_work);
}

} // namespace mcrf::render
