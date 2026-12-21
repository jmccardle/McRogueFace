#include "render/RenderContext.h"
#include "render/RenderDevice.h"
#include "render/Geometry.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace mcrf::render {

namespace {
[[noreturn]] void scopeOrderBroken(const char* what) {
    std::fprintf(stderr, "mcrogueface: internal error: RenderContext %s closed out of order\n", what);
    std::abort();
}
[[noreturn]] void internalError(const char* what) {
    std::fprintf(stderr, "mcrogueface: internal error: RenderContext: %s\n", what);
    std::abort();
}
// A transient target that no outermost pass has lent for this many closes is destroyed. A
// frame closes about three (the scene, the profiler, the overlay), so about 80 frames.
constexpr unsigned kTransientIdleLimit = 240;
} // namespace

RenderContext::RenderContext(RenderDevice& device, SurfaceId surface)
    : device_(device), surface_(surface) {
    frame_.surface = surface;
    detail::attachRecordedUses(&uses_);
}

RenderContext::~RenderContext() { detail::detachRecordedUses(&uses_); }

// ---- Recorded uses ------------------------------------------------------------------------

void RenderContext::noteRecordedWrite(TextureHandle target) {
    if (target) detail::noteWrite(uses_, target);
    else detail::noteWrite(uses_, surface_);
}

bool RenderContext::hasRecordedUse(TextureHandle h) const { return detail::hasUse(uses_, h); }
bool RenderContext::hasRecordedWrite(TextureHandle h) const { return detail::hasWrite(uses_, h); }
bool RenderContext::recordedUse(TextureHandle h) { return detail::anyUse(h); }
bool RenderContext::recordedUse(ShaderHandle h) { return detail::anyUse(h); }
bool RenderContext::recordedWrite(TextureHandle h) { return detail::anyWrite(h); }
bool RenderContext::recordedWrite(SurfaceId s) { return detail::anyWrite(s); }

void RenderContext::assertNotRecorded(TextureHandle h, const char* what) {
#ifndef NDEBUG
    if (recordedUse(h)) {
        std::fprintf(stderr,
                     "mcrogueface: internal error: %s: texture %u uploaded after a recorded use in "
                     "the same frame (#755 S8: the recorded draw would see the new texels)\n",
                     what, h.id);
        std::abort();
    }
#else
    (void)h; (void)what;
#endif
}

void RenderContext::assertNoRecordedWrite(TextureHandle h, const char* what) {
#ifndef NDEBUG
    if (recordedWrite(h)) {
        std::fprintf(stderr,
                     "mcrogueface: internal error: %s: target %u read while a recorded pass has not "
                     "drawn it yet (#755 S8: submit first, RenderContext::read)\n", what, h.id);
        std::abort();
    }
#else
    (void)h; (void)what;
#endif
}

void RenderContext::assertNoRecordedWrite(SurfaceId s, const char* what) {
#ifndef NDEBUG
    if (recordedWrite(s)) {
        std::fprintf(stderr,
                     "mcrogueface: internal error: %s: surface %u read while a recorded pass has not "
                     "drawn it yet (#755 S8: submit first, RenderContext::read)\n", what, s.id);
        std::abort();
    }
#else
    (void)s; (void)what;
#endif
}

void RenderContext::draw(const Vertex* vertices, std::size_t count, TextureHandle texture,
                         Pipeline pipeline, UniformSpan uniforms) {
    drawCmd(vertices, count, texture, pipeline, uniforms, false);
}

void RenderContext::drawList(const Vertex* vertices, std::size_t count, TextureHandle texture,
                             Pipeline pipeline, UniformSpan uniforms) {
    drawCmd(vertices, count, texture, pipeline, uniforms, true);
}

void RenderContext::noteTexture(TextureHandle t) {
    if (!t || t == noted_texture_) return;
    noteRecordedUse(t);
    noted_texture_ = t;
}

void RenderContext::noteShader(ShaderHandle sh) {
    if (!sh || sh == noted_shader_) return;
    noteRecordedUse(sh);
    noted_shader_ = sh;
}

namespace {
// What a caller can get wrong in a draw is reported at the draw (the device's own checks run at
// submit, inside a pass scope's destructor, where they could only terminate).
void checkUniforms(const char* what, Pipeline pipeline, UniformSpan uniforms, std::size_t arena,
                   const Uniform* data) {
    if (!uniforms.count) return;
    if (std::size_t(uniforms.first) + uniforms.count > arena)
        throw std::logic_error(std::string(what) + ": uniform span outside this frame's snapshots");
    if (!pipeline.shader)
        throw DeviceError(std::string(what) + ": uniforms given to a draw without a shader");
    for (std::uint32_t i = 0; i < uniforms.count; ++i) {
        const Uniform& u = data[uniforms.first + i];
        if (u.count < 1 || u.count > 4)
            throw DeviceError(std::string(what) + ": uniform '" + uniformName(u.name) + "' has " +
                              std::to_string(u.count) + " components (1-4)");
    }
}
} // namespace

void RenderContext::drawCmd(const Vertex* vertices, std::size_t count, TextureHandle texture,
                            Pipeline pipeline, UniformSpan uniforms, bool as_list) {
    if (count == 0) return;
    checkUniforms("RenderContext::draw", pipeline, uniforms, frame_.uniforms.size(), frame_.uniforms.data());
    requireTarget();
    assertDeviceThread("RenderContext::draw");
    DrawCmd cmd;
    cmd.first_vertex = static_cast<std::uint32_t>(frame_.vertices.size());
    cmd.vertex_count = static_cast<std::uint32_t>(count);
    cmd.texture = texture;
    cmd.pipeline = pipeline;
    cmd.uniforms = uniforms;
    cmd.transform = transforms_.back();
    cmd.as_list = as_list;
    frame_.vertices.insert(frame_.vertices.end(), vertices, vertices + count);
    frame_.cmds.push_back(cmd);
    noteTexture(texture);
    noteShader(pipeline.shader);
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
    checkUniforms("RenderContext::drawSmallStrip", pipeline, uniforms, frame_.uniforms.size(),
                  frame_.uniforms.data());
    if (n < 3) return;
    requireTarget();
    assertDeviceThread("RenderContext::drawSmallStrip");
    // sf::RenderTarget::draw, vertexCount <= 4: each position through states.transform
    // (sf::Transform::transformPoint, which is Affine2D::apply), the rest copied.
    const Affine2D full = transforms_.back() * t;
    Vertex placed[4];
    for (std::size_t i = 0; i < n; ++i) {
        placed[i] = strip[i];
        placed[i].pos = full.apply(strip[i].pos);
    }
    // Into the scratch, then the arena: stripToList reserves exactly what it adds, which on the
    // growing arena would reallocate on every draw.
    quad_.clear();
    geom::stripToList(placed, n, quad_);
    DrawCmd cmd;   // transform: identity, as SFML's vertex cache loads it
    cmd.first_vertex = static_cast<std::uint32_t>(frame_.vertices.size());
    frame_.vertices.insert(frame_.vertices.end(), quad_.begin(), quad_.end());
    cmd.vertex_count = static_cast<std::uint32_t>(quad_.size());
    cmd.texture = texture;
    cmd.pipeline = pipeline;
    cmd.uniforms = uniforms;
    frame_.cmds.push_back(cmd);
    noteTexture(texture);
    noteShader(pipeline.shader);
    stats_.draws++;
    stats_.vertices += cmd.vertex_count;
}

UniformSpan RenderContext::uniforms(std::initializer_list<Uniform> values) {
    return uniforms(values.begin(), values.size());
}

UniformSpan RenderContext::uniforms(const Uniform* values, std::size_t count) {
    if (passes_.empty())
        throw std::logic_error("RenderContext::uniforms: no pass is open");
    UniformSpan span{static_cast<std::uint32_t>(frame_.uniforms.size()), static_cast<std::uint32_t>(count)};
    frame_.uniforms.insert(frame_.uniforms.end(), values, values + count);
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
    assertDeviceThread("RenderContext::beginPass");
    // The scope this one opens in stops here: its draws so far run before this scope's.
    if (!passes_.empty()) endSegment(passes_.back());
    PassState st{target, size, view, own, own ? clear : std::nullopt,
                 static_cast<std::uint32_t>(frame_.cmds.size())};
    passes_.push_back(st);
    noteRecordedWrite(target);   // null: the backbuffer
    transforms_.push_back(Affine2D{});   // a pass starts at identity
    pass_base_.push_back(transforms_.size());
    stats_.passes++;
    return PassScope(this, passes_.size());
}

void RenderContext::endSegment(PassState& p) {
    const std::uint32_t end = static_cast<std::uint32_t>(frame_.cmds.size());
    const std::uint32_t count = end - p.first_cmd;
    if (count || p.clear) {
        Pass pass;
        pass.target = p.target;
        pass.clear = p.clear;
        pass.view = p.view;
        pass.first_cmd = p.first_cmd;
        pass.cmd_count = count;
        frame_.passes.push_back(pass);
        p.clear.reset();
    }
    p.first_cmd = end;
}

RenderContext::PassScope RenderContext::beginPass(const Target& target, std::optional<mcrf::Color> clear,
                                                  const View& view) {
    if (!target) throw std::logic_error("RenderContext::beginPass: the target has no texture");
    return open(target.handle(), target.size(), clear, view, true);
}

RenderContext::PassScope RenderContext::beginBackbufferPass(std::optional<mcrf::Color> clear,
                                                            const View& view) {
    device_.acquireBackbuffer(surface_);   // throws DeviceError here, not at submit
    return open(TextureHandle{}, device_.backbufferSize(surface_), clear, view, true);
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
    endSegment(passes_.back());
    passes_.pop_back();
    pass_base_.pop_back();
    transforms_.pop_back();
    if (!passes_.empty()) {
        // The outer scope resumes in a new segment, in its own view (Pass::view).
        passes_.back().first_cmd = static_cast<std::uint32_t>(frame_.cmds.size());
        return;
    }
    submit();
    endOfFrame();
}

void RenderContext::submit() {
    if (!frame_.passes.empty()) device_.submit(frame_);
    frame_.vertices.clear();
    frame_.cmds.clear();
    frame_.passes.clear();
    for (PassState& p : passes_) p.first_cmd = 0;
    noteSubmitted();
    noted_texture_ = {};
    noted_shader_ = {};
}

void RenderContext::flush() {
    assertDeviceThread("RenderContext::flush");
    // Only the innermost scope can have a segment under way (opening one ends the outer's).
    if (!passes_.empty()) endSegment(passes_.back());
    if (frame_.passes.empty()) return;
    submit();
    collectReleased();   // what was released while recorded commands named it
}

Image RenderContext::read(TextureHandle target, mcrf::IntRect region) {
    flush();
    if (!target) return device_.readBackbuffer(surface_);
    return device_.read(target, region);
}

void RenderContext::endOfFrame() {
    // Transients may be lent again only once nothing recorded can sample them.
    if (!frame_.cmds.empty() || !frame_.passes.empty())
        internalError("transients returned to the pool before the frame was submitted");
    frame_.uniforms.clear();   // the frame's snapshots end
    // Transients go back to the pool; ones unused for a while are destroyed.
    for (auto& t : pool_) {
        if (t->lent) { t->lent = false; t->idle = 0; }
        else ++t->idle;
    }
    pool_.erase(std::remove_if(pool_.begin(), pool_.end(),
                               [](const std::unique_ptr<Transient>& t) { return t->idle > kTransientIdleLimit; }),
                pool_.end());
    collectReleased();   // textures and shaders released while recorded commands named them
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

void RenderContext::runNative(const std::function<void()>& gl_work) {
    if (!device_.caps().native_gl)
        throw DeviceError("RenderContext::runNative: this device has no native GL");
    requireTarget();
    flush();
    device_.runNative(surface_, passes_.back().target, gl_work);
}

} // namespace mcrf::render
