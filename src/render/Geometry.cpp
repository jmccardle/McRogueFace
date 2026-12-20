// #755 S3: engine tessellation, ported from SFML 2.6 (see Geometry.h). SFML is (c) Laurent
// Gomila, zlib licence: see THIRD_PARTY_LICENSES.md (`sfml-port`).
#include "render/Geometry.h"
#include "render/RenderContext.h"

#include <cmath>

// Each function names the SFML 2.6 code it ports (modules/SFML, src/SFML/Graphics/). Keep the
// arithmetic as it is there, operation for operation: the pixels depend on the last bit.

namespace mcrf::render {
namespace geom {

namespace {
// Shape.cpp: computeNormal, dotProduct.
mcrf::Vector2f computeNormal(mcrf::Vector2f p1, mcrf::Vector2f p2) {
    mcrf::Vector2f normal(p1.y - p2.y, p2.x - p1.x);
    const float length = std::sqrt(normal.x * normal.x + normal.y * normal.y);
    if (length != 0.f) {
        normal.x /= length;
        normal.y /= length;
    }
    return normal;
}

float dotProduct(mcrf::Vector2f p1, mcrf::Vector2f p2) { return p1.x * p2.x + p1.y * p2.y; }
} // namespace

// Transformable.cpp: getTransform.
Affine2D placement(mcrf::Vector2f position, mcrf::Vector2f origin, float rotation, mcrf::Vector2f scale) {
    const float angle = -rotation * 3.141592654f / 180.f;
    const float cosine = std::cos(angle);
    const float sine = std::sin(angle);
    const float sxc = scale.x * cosine;
    const float syc = scale.y * cosine;
    const float sxs = scale.x * sine;
    const float sys = scale.y * sine;
    const float tx = -origin.x * sxc - origin.y * sys + position.x;
    const float ty = origin.x * sxs - origin.y * syc + position.y;
    return {sxc, sys, tx, -sxs, syc, ty};
}

// Transform.cpp: transformRect (transformPoint is Affine2D::apply).
mcrf::FloatRect transformRect(const Affine2D& t, const mcrf::FloatRect& r) {
    const mcrf::Vector2f points[] = {
        t.apply({r.left, r.top}),
        t.apply({r.left, r.top + r.height}),
        t.apply({r.left + r.width, r.top}),
        t.apply({r.left + r.width, r.top + r.height}),
    };
    float left = points[0].x, top = points[0].y, right = points[0].x, bottom = points[0].y;
    for (int i = 1; i < 4; ++i) {
        if (points[i].x < left) left = points[i].x;
        else if (points[i].x > right) right = points[i].x;
        if (points[i].y < top) top = points[i].y;
        else if (points[i].y > bottom) bottom = points[i].y;
    }
    return mcrf::FloatRect(left, top, right - left, bottom - top);
}

// VertexArray.cpp: getBounds.
mcrf::FloatRect bounds(const Vertex* v, std::size_t n) {
    if (n == 0) return mcrf::FloatRect(0.f, 0.f, 0.f, 0.f);
    float left = v[0].pos.x, top = v[0].pos.y, right = v[0].pos.x, bottom = v[0].pos.y;
    for (std::size_t i = 1; i < n; ++i) {
        const mcrf::Vector2f p = v[i].pos;
        if (p.x < left) left = p.x;
        else if (p.x > right) right = p.x;
        if (p.y < top) top = p.y;
        else if (p.y > bottom) bottom = p.y;
    }
    return mcrf::FloatRect(left, top, right - left, bottom - top);
}

// RectangleShape.cpp: getPoint.
mcrf::Vector2f rectPoint(mcrf::Vector2f size, std::size_t i) {
    switch (i) {
        default:
        case 0: return {0.f, 0.f};
        case 1: return {size.x, 0.f};
        case 2: return {size.x, size.y};
        case 3: return {0.f, size.y};
    }
}

// CircleShape.cpp: getPoint.
mcrf::Vector2f circlePoint(float radius, std::size_t count, std::size_t i) {
    static const float pi = 3.141592654f;
    const float angle = static_cast<float>(i) * 2.f * pi / static_cast<float>(count) - pi / 2.f;
    const float x = std::cos(angle) * radius;
    const float y = std::sin(angle) * radius;
    return {radius + x, radius + y};
}

void fanToList(const Vertex* v, std::size_t n, std::vector<Vertex>& out) {
    if (n < 3) return;
    out.reserve(out.size() + (n - 2) * 3);
    for (std::size_t i = 0; i + 2 < n; ++i) {
        out.push_back(v[0]);
        out.push_back(v[i + 1]);
        out.push_back(v[i + 2]);
    }
}

void stripToList(const Vertex* v, std::size_t n, std::vector<Vertex>& out) {
    if (n < 3) return;
    out.reserve(out.size() + (n - 2) * 3);
    for (std::size_t i = 0; i + 2 < n; ++i) {
        if (i % 2 == 0) { out.push_back(v[i]); out.push_back(v[i + 1]); }
        else            { out.push_back(v[i + 1]); out.push_back(v[i]); }
        out.push_back(v[i + 2]);
    }
}

void colorize(std::vector<Vertex>& v, mcrf::Color c) {
    for (Vertex& x : v) x.color = c;
}

// Shape.cpp: update, updateTexCoords, updateOutline.
void tessellate(const mcrf::Vector2f* points, std::size_t count, float outline_thickness,
                const mcrf::IntRect& texture_rect, Tessellation& out) {
    out.fill.clear();
    out.outline.clear();
    if (count < 3) {
        out.inside_bounds = out.bounds = mcrf::FloatRect(0.f, 0.f, 0.f, 0.f);
        return;
    }

    // The fan: centre, the points, the first point again.
    std::vector<Vertex> fan(count + 2);
    for (std::size_t i = 0; i < count; ++i) fan[i + 1].pos = points[i];
    fan[count + 1].pos = fan[1].pos;
    fan[0] = fan[1];   // so that the bounds are those of the points
    out.inside_bounds = bounds(fan.data(), fan.size());
    const mcrf::FloatRect& ib = out.inside_bounds;
    fan[0].pos.x = ib.left + ib.width / 2;
    fan[0].pos.y = ib.top + ib.height / 2;

    const mcrf::FloatRect tr(static_cast<float>(texture_rect.left), static_cast<float>(texture_rect.top),
                             static_cast<float>(texture_rect.width), static_cast<float>(texture_rect.height));
    for (Vertex& v : fan) {
        const float xratio = ib.width > 0 ? (v.pos.x - ib.left) / ib.width : 0;
        const float yratio = ib.height > 0 ? (v.pos.y - ib.top) / ib.height : 0;
        v.uv.x = tr.left + tr.width * xratio;
        v.uv.y = tr.top + tr.height * yratio;
    }
    fanToList(fan.data(), fan.size(), out.fill);

    if (outline_thickness == 0.f) {
        out.bounds = out.inside_bounds;
        return;
    }

    // The strip: each point, then the point extruded along the mitred normal of its two edges.
    std::vector<Vertex> strip((count + 1) * 2);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t index = i + 1;
        const mcrf::Vector2f p0 = (i == 0) ? fan[count].pos : fan[index - 1].pos;
        const mcrf::Vector2f p1 = fan[index].pos;
        const mcrf::Vector2f p2 = fan[index + 1].pos;

        mcrf::Vector2f n1 = computeNormal(p0, p1);
        mcrf::Vector2f n2 = computeNormal(p1, p2);

        // Point the normals away from the centre (this depends on the points' order).
        const mcrf::Vector2f to_centre(fan[0].pos.x - p1.x, fan[0].pos.y - p1.y);
        if (dotProduct(n1, to_centre) > 0) n1 = mcrf::Vector2f(-n1.x, -n1.y);
        if (dotProduct(n2, to_centre) > 0) n2 = mcrf::Vector2f(-n2.x, -n2.y);

        const float factor = 1.f + (n1.x * n2.x + n1.y * n2.y);
        const mcrf::Vector2f normal((n1.x + n2.x) / factor, (n1.y + n2.y) / factor);

        strip[i * 2 + 0].pos = p1;
        strip[i * 2 + 1].pos = mcrf::Vector2f(p1.x + normal.x * outline_thickness,
                                              p1.y + normal.y * outline_thickness);
    }
    strip[count * 2 + 0].pos = strip[0].pos;
    strip[count * 2 + 1].pos = strip[1].pos;
    out.bounds = bounds(strip.data(), strip.size());
    stripToList(strip.data(), strip.size(), out.outline);
}

} // namespace geom

// ---- Shape ----------------------------------------------------------------------------------

// Transformable.cpp: setRotation.
void Shape::setRotation(float degrees) {
    rotation_ = std::fmod(degrees, 360.f);
    if (rotation_ < 0) rotation_ += 360.f;
}

const geom::Tessellation& Shape::geometry() const {
    if (dirty_) {
        const std::size_t n = pointCount();
        points_.resize(n);
        for (std::size_t i = 0; i < n; ++i) points_[i] = point(i);
        geom::tessellate(points_.data(), n, outline_thickness_, mcrf::IntRect(), geo_);
        dirty_ = false;
        fill_colored_ = outline_colored_ = false;
    }
    if (!fill_colored_) { geom::colorize(geo_.fill, fill_color_); fill_colored_ = true; }
    if (!outline_colored_) { geom::colorize(geo_.outline, outline_color_); outline_colored_ = true; }
    return geo_;
}

mcrf::FloatRect Shape::getLocalBounds() const { return geometry().bounds; }

mcrf::FloatRect Shape::getGlobalBounds() const { return geom::transformRect(getTransform(), getLocalBounds()); }

// Shape.cpp: draw.
void Shape::draw(RenderContext& ctx) const {
    const geom::Tessellation& g = geometry();
    auto placed = ctx.push(getTransform());
    ctx.draw(g.fill);
    if (outline_thickness_ != 0) ctx.draw(g.outline);
}

void Shape::draw(RenderContext& ctx, const Affine2D& states) const {
    auto outer = ctx.push(states);
    draw(ctx);
}

// Sprite.cpp
void Sprite::setRotation(float degrees) {
    rotation_ = std::fmod(degrees, 360.f);
    if (rotation_ < 0) rotation_ += 360.f;
}

mcrf::FloatRect Sprite::getLocalBounds() const {
    const float width = static_cast<float>(std::abs(rect_.width));
    const float height = static_cast<float>(std::abs(rect_.height));
    return mcrf::FloatRect(0.f, 0.f, width, height);
}

mcrf::FloatRect Sprite::getGlobalBounds() const {
    return geom::transformRect(getTransform(), getLocalBounds());
}

void Sprite::draw(RenderContext& ctx, TextureHandle texture, Pipeline pipeline) const {
    draw(ctx, texture, Affine2D{}, pipeline);
}

void Sprite::draw(RenderContext& ctx, TextureHandle texture, const Affine2D& states, Pipeline pipeline,
                  UniformSpan uniforms) const {
    if (rect_.width == 0 || rect_.height == 0) return;   // nothing to draw (no area)
    const mcrf::FloatRect b = getLocalBounds();
    const float left = static_cast<float>(rect_.left);
    const float right = left + rect_.width;
    const float top = static_cast<float>(rect_.top);
    const float bottom = top + rect_.height;
    const Vertex strip[4] = {
        {{0.f, 0.f}, color_, {left, top}},
        {{0.f, b.height}, color_, {left, bottom}},
        {{b.width, 0.f}, color_, {right, top}},
        {{b.width, b.height}, color_, {right, bottom}},
    };
    // states.transform *= getTransform(), then the vertex cache (RenderContext::drawSmallStrip).
    ctx.drawSmallStrip(strip, 4, states * getTransform(), texture, pipeline, uniforms);
}

} // namespace mcrf::render
