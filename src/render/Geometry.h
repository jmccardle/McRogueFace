#pragma once
// #755 S3: engine tessellation (plan-755 §3), ported from SFML 2.6 sf::Shape, sf::RectangleShape,
// sf::CircleShape, sf::ConvexShape and sf::Transformable. Engine code; no backend header.
//
// PIXEL PARITY. Every computation is SFML's, operation for operation, so the vertices, bounds
// and transforms are bit-identical to what SFML produced (the port was compared vertex by
// vertex against SFML 2.6, and the desktop snippet shots are byte-identical).
// Two things differ, neither visible:
//   - the output is a triangle list (RenderContext::draw takes nothing else): a shape's fill,
//     a fan in SFML, and its outline, a strip, become the same triangles, each with its
//     vertices in the order OpenGL assembles them from the fan or strip;
//   - a Shape is drawn under its transform pushed on the context, where SFML combined it into
//     the draw's RenderStates; RenderContext::push combines exactly as sf::Transform does.
// Shapes are drawn with any number of vertices > 4 in SFML too, so SFML's CPU pre-transform of
// draws of 4 vertices or fewer never applied to them, then or now.

#include "render/RenderTypes.h"

#include <cstddef>
#include <vector>

namespace mcrf::render {

class RenderContext;

namespace geom {

// sf::Transformable::getTransform: scale, then rotate (degrees, clockwise on screen) about
// `origin`, then place `origin` at `position`.
Affine2D placement(mcrf::Vector2f position, mcrf::Vector2f origin = {0.f, 0.f},
                   float rotation = 0.f, mcrf::Vector2f scale = {1.f, 1.f});

// sf::Transform::transformRect: the axis-aligned box of the four transformed corners.
mcrf::FloatRect transformRect(const Affine2D& t, const mcrf::FloatRect& r);

// sf::VertexArray::getBounds: the axis-aligned box of the positions ({0,0,0,0} when n == 0).
mcrf::FloatRect bounds(const Vertex* v, std::size_t n);

// The points of the stock shapes, as their getPoint(i).
mcrf::Vector2f rectPoint(mcrf::Vector2f size, std::size_t i);                // 4 points, clockwise from (0, 0)
mcrf::Vector2f circlePoint(float radius, std::size_t count, std::size_t i);  // from the top, clockwise

// Primitive conversion. Appends to `out` the triangles OpenGL draws for a fan or a strip of
// `n` vertices, in its vertex order (fan i: 0, i+1, i+2; strip i: i, i+1, i+2 for even i and
// i+1, i, i+2 for odd i). Fewer than 3 vertices append nothing.
void fanToList(const Vertex* v, std::size_t n, std::vector<Vertex>& out);
void stripToList(const Vertex* v, std::size_t n, std::vector<Vertex>& out);

// sf::Shape::update for a polygon of `n` points in local coordinates: the fill (SFML's fan:
// the inside box's centre, the points, the first point again) and, when `outline_thickness`
// is not 0, the outline (SFML's strip, extruded along the mitred normals: positive outwards,
// negative inwards), both as triangle lists. Texture coordinates map the inside box onto
// `texture_rect`, as sf::Shape::updateTexCoords. Colours are set by colorize(). With n < 3
// everything is empty and both boxes are {0,0,0,0}.
struct Tessellation {
    std::vector<Vertex> fill;
    std::vector<Vertex> outline;
    mcrf::FloatRect inside_bounds;   // the points' box
    mcrf::FloatRect bounds;          // with the outline: sf::Shape::getLocalBounds
};
void tessellate(const mcrf::Vector2f* points, std::size_t n, float outline_thickness,
                const mcrf::IntRect& texture_rect, Tessellation& out);
void colorize(std::vector<Vertex>& v, mcrf::Color c);

} // namespace geom

// A retained shape: sf::Shape and sf::Transformable, minus textures (the engine draws no
// textured shape). Geometry is rebuilt lazily, when a property it depends on changed; a move
// or a colour change does not re-tessellate. Defaults are SFML's: white fill and outline,
// thickness 0, at (0, 0) with origin (0, 0), rotation 0 and scale 1.
class Shape {
public:
    virtual ~Shape() = default;

    void setPosition(mcrf::Vector2f p) { position_ = p; }
    void setPosition(float x, float y) { position_ = {x, y}; }
    const mcrf::Vector2f& getPosition() const { return position_; }
    void move(float dx, float dy) { position_.x += dx; position_.y += dy; }
    void move(mcrf::Vector2f d) { move(d.x, d.y); }
    void setOrigin(mcrf::Vector2f o) { origin_ = o; }
    void setOrigin(float x, float y) { origin_ = {x, y}; }
    const mcrf::Vector2f& getOrigin() const { return origin_; }
    // Degrees, kept in [0, 360) as sf::Transformable::setRotation keeps it.
    void setRotation(float degrees);
    float getRotation() const { return rotation_; }
    void setScale(mcrf::Vector2f s) { scale_ = s; }
    const mcrf::Vector2f& getScale() const { return scale_; }
    Affine2D getTransform() const { return geom::placement(position_, origin_, rotation_, scale_); }

    void setFillColor(mcrf::Color c) { fill_color_ = c; fill_colored_ = false; }
    const mcrf::Color& getFillColor() const { return fill_color_; }
    void setOutlineColor(mcrf::Color c) { outline_color_ = c; outline_colored_ = false; }
    const mcrf::Color& getOutlineColor() const { return outline_color_; }
    void setOutlineThickness(float t) { if (t != outline_thickness_) { outline_thickness_ = t; invalidate(); } }
    float getOutlineThickness() const { return outline_thickness_; }

    // sf::Shape::getLocalBounds (outline included) and getGlobalBounds (that, transformed).
    mcrf::FloatRect getLocalBounds() const;
    mcrf::FloatRect getGlobalBounds() const;

    // The fill, then the outline when the thickness is not 0, under ctx's transform * this
    // shape's (sf::Shape::draw). The second form puts `states` between them, as
    // target.draw(shape, states) did.
    void draw(RenderContext& ctx) const;
    void draw(RenderContext& ctx, const Affine2D& states) const;

    // The tessellation, up to date (local coordinates, colours applied).
    const geom::Tessellation& geometry() const;

protected:
    virtual std::size_t pointCount() const = 0;
    virtual mcrf::Vector2f point(std::size_t i) const = 0;
    void invalidate() { dirty_ = true; }

private:
    mcrf::Vector2f position_{0.f, 0.f}, origin_{0.f, 0.f}, scale_{1.f, 1.f};
    float rotation_ = 0.f;
    mcrf::Color fill_color_{255, 255, 255}, outline_color_{255, 255, 255};
    float outline_thickness_ = 0.f;

    mutable geom::Tessellation geo_;
    mutable std::vector<mcrf::Vector2f> points_;   // scratch for tessellate()
    mutable bool dirty_ = true, fill_colored_ = false, outline_colored_ = false;
};

// sf::RectangleShape.
class RectShape : public Shape {
public:
    explicit RectShape(mcrf::Vector2f size = {0.f, 0.f}) : size_(size) {}
    void setSize(mcrf::Vector2f s) { if (s != size_) { size_ = s; invalidate(); } }
    const mcrf::Vector2f& getSize() const { return size_; }
protected:
    std::size_t pointCount() const override { return 4; }
    mcrf::Vector2f point(std::size_t i) const override { return geom::rectPoint(size_, i); }
private:
    mcrf::Vector2f size_;
};

// sf::CircleShape: a regular polygon of point_count points inscribed in the circle of `radius`
// whose box's top-left is (0, 0).
class CircleShape : public Shape {
public:
    explicit CircleShape(float radius = 0.f, std::size_t point_count = 30)
        : radius_(radius), point_count_(point_count) {}
    void setRadius(float r) { if (r != radius_) { radius_ = r; invalidate(); } }
    float getRadius() const { return radius_; }
    void setPointCount(std::size_t n) { if (n != point_count_) { point_count_ = n; invalidate(); } }
    std::size_t getPointCount() const { return point_count_; }
protected:
    std::size_t pointCount() const override { return point_count_; }
    mcrf::Vector2f point(std::size_t i) const override { return geom::circlePoint(radius_, point_count_, i); }
private:
    float radius_;
    std::size_t point_count_;
};

// sf::ConvexShape: the caller's points, in order (clockwise or not: the outline's normals are
// turned outwards either way). A concave polygon draws as SFML draws it, as a fan.
class ConvexShape : public Shape {
public:
    explicit ConvexShape(std::size_t point_count = 0) : points_(point_count, mcrf::Vector2f(0.f, 0.f)) {}
    void setPointCount(std::size_t n) { points_.resize(n, mcrf::Vector2f(0.f, 0.f)); invalidate(); }
    std::size_t getPointCount() const { return points_.size(); }
    void setPoint(std::size_t i, mcrf::Vector2f p) { points_.at(i) = p; invalidate(); }
    mcrf::Vector2f getPoint(std::size_t i) const { return points_.at(i); }
protected:
    std::size_t pointCount() const override { return points_.size(); }
    mcrf::Vector2f point(std::size_t i) const override { return points_[i]; }
private:
    std::vector<mcrf::Vector2f> points_;
};

// sf::Sprite (S4): a textured quad with sf::Transformable's placement. The sprite holds no
// texture: the draw names it (a sprite may be set up on any thread, while a device texture is
// used on the device thread only, render/Texture.h). Defaults are SFML's: an empty texture
// rect, white, at (0, 0) with origin (0, 0), rotation 0 and scale 1.
// Its four vertices are sf::Sprite's (updatePositions / updateTexCoords: corners from the
// rect's absolute size, texture coordinates from its signed edges, so a negative width or
// height mirrors), drawn with RenderContext::drawSmallStrip, which transforms them on the CPU
// as SFML transforms every draw of 4 vertices or fewer: the pixels are sf::Sprite's.
class Sprite {
public:
    void setPosition(mcrf::Vector2f p) { position_ = p; }
    void setPosition(float x, float y) { position_ = {x, y}; }
    const mcrf::Vector2f& getPosition() const { return position_; }
    void move(mcrf::Vector2f d) { position_.x += d.x; position_.y += d.y; }
    void setOrigin(mcrf::Vector2f o) { origin_ = o; }
    void setOrigin(float x, float y) { origin_ = {x, y}; }
    const mcrf::Vector2f& getOrigin() const { return origin_; }
    void setRotation(float degrees);   // kept in [0, 360), as sf::Transformable keeps it
    float getRotation() const { return rotation_; }
    void setScale(mcrf::Vector2f s) { scale_ = s; }
    void setScale(float x, float y) { scale_ = {x, y}; }
    const mcrf::Vector2f& getScale() const { return scale_; }
    Affine2D getTransform() const { return geom::placement(position_, origin_, rotation_, scale_); }

    void setTextureRect(const mcrf::IntRect& r) { rect_ = r; }
    const mcrf::IntRect& getTextureRect() const { return rect_; }
    void setColor(mcrf::Color c) { color_ = c; }
    const mcrf::Color& getColor() const { return color_; }

    // sf::Sprite::getLocalBounds ({0, 0, |w|, |h|} of the rect) and getGlobalBounds.
    mcrf::FloatRect getLocalBounds() const;
    mcrf::FloatRect getGlobalBounds() const;

    // Under ctx's transform * this sprite's (sf::Sprite::draw); the second form puts `states`
    // between them, as target.draw(sprite, states) did. An empty rect draws nothing.
    void draw(RenderContext& ctx, TextureHandle texture, Pipeline pipeline = {}) const;
    void draw(RenderContext& ctx, TextureHandle texture, const Affine2D& states, Pipeline pipeline = {},
              UniformSpan uniforms = {}) const;

private:
    mcrf::Vector2f position_{0.f, 0.f}, origin_{0.f, 0.f}, scale_{1.f, 1.f};
    float rotation_ = 0.f;
    mcrf::IntRect rect_{0, 0, 0, 0};
    mcrf::Color color_{255, 255, 255};
};

} // namespace mcrf::render
