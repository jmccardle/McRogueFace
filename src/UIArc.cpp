#include "UIArc.h"
#include "InputDocs.h"
#include "PyWrap.h"
#include "McRFPy_Doc.h"
#include "McRFPy_API.h"
#include "PythonObjectCache.h"
#include "PyAlignment.h"
#include "UIFrame.h"          // parent= kwarg: Frame parent type
#include "UICaption.h"        // parent= kwarg: needed for ATTACH macro instantiation
#include "PyGridData.h"           // parent= kwarg: Grid/GridView parent type
#include "PySceneObject.h"    // parent= kwarg: Scene parent type
#include <cmath>
#include <algorithm>
#include <sstream>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

UIArc::UIArc()
    : center(0.0f, 0.0f), radius(0.0f), start_angle(0.0f), end_angle(90.0f),
      color(mcrf::Color::White), thickness(1.0f), vertices_dirty(true)
{
    position = center;
}

UIArc::UIArc(mcrf::Vector2f center, float radius, float startAngle, float endAngle,
             mcrf::Color color, float thickness)
    : center(center), radius(radius), start_angle(startAngle), end_angle(endAngle),
      color(color), thickness(thickness), vertices_dirty(true)
{
    position = center;
}

UIArc::UIArc(const UIArc& other)
    : UIDrawable(other),
      center(other.center),
      radius(other.radius),
      start_angle(other.start_angle),
      end_angle(other.end_angle),
      color(other.color),
      thickness(other.thickness),
      vertices_dirty(true)
{
}

UIArc& UIArc::operator=(const UIArc& other) {
    if (this != &other) {
        UIDrawable::operator=(other);
        center = other.center;
        radius = other.radius;
        start_angle = other.start_angle;
        end_angle = other.end_angle;
        color = other.color;
        thickness = other.thickness;
        vertices_dirty = true;
    }
    return *this;
}

UIArc::UIArc(UIArc&& other) noexcept
    : UIDrawable(std::move(other)),
      center(other.center),
      radius(other.radius),
      start_angle(other.start_angle),
      end_angle(other.end_angle),
      color(other.color),
      thickness(other.thickness),
      vertices(std::move(other.vertices)),
      vertices_dirty(other.vertices_dirty)
{
}

UIArc& UIArc::operator=(UIArc&& other) noexcept {
    if (this != &other) {
        UIDrawable::operator=(std::move(other));
        center = other.center;
        radius = other.radius;
        start_angle = other.start_angle;
        end_angle = other.end_angle;
        color = other.color;
        thickness = other.thickness;
        vertices = std::move(other.vertices);
        vertices_dirty = other.vertices_dirty;
    }
    return *this;
}

void UIArc::rebuildVertices() {
    vertices.clear();
    std::vector<mcrf::render::Vertex> strip;   // inner, outer, inner, outer, ...

    // Calculate the arc parameters
    float inner_radius = radius - thickness / 2.0f;
    float outer_radius = radius + thickness / 2.0f;

    if (inner_radius < 0) inner_radius = 0;

    // Normalize angles
    float start_rad = start_angle * M_PI / 180.0f;
    float end_rad = end_angle * M_PI / 180.0f;

    // Calculate number of segments based on arc length
    float angle_span = end_rad - start_rad;
    int num_segments = std::max(3, static_cast<int>(std::abs(angle_span * radius) / 5.0f));
    num_segments = std::min(num_segments, 100);  // Cap at 100 segments

    float angle_step = angle_span / num_segments;

    // Apply opacity to color
    mcrf::Color render_color = color;
    render_color.a = static_cast<std::uint8_t>(render_color.a * opacity);

    // Build the triangle strip
    for (int i = 0; i <= num_segments; ++i) {
        float angle = start_rad + i * angle_step;
        float cos_a = std::cos(angle);
        float sin_a = std::sin(angle);

        // Inner vertex
        mcrf::Vector2f inner_pos(
            center.x + inner_radius * cos_a,
            center.y + inner_radius * sin_a
        );
        strip.push_back({inner_pos, render_color, {0.f, 0.f}});

        // Outer vertex
        mcrf::Vector2f outer_pos(
            center.x + outer_radius * cos_a,
            center.y + outer_radius * sin_a
        );
        strip.push_back({outer_pos, render_color, {0.f, 0.f}});
    }
    mcrf::render::geom::stripToList(strip.data(), strip.size(), vertices);

    vertices_dirty = false;
}

void UIArc::render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx) {
    if (!visible) return;

    if (vertices_dirty) {
        rebuildVertices();
    }

    // #692: the vertices stay in unrotated parent coordinates (around `center`, which is
    // `position`); drawAffine() places them at pos - S*origin and turns them about pos.
    auto placed = ctx.push(drawAffine(offset));
    ctx.draw(vertices);
}

bool UIArc::containsLocal(mcrf::Vector2f local) const {
    const float dist = std::sqrt(local.x * local.x + local.y * local.y);
    float inner_radius = radius - thickness / 2.0f;
    const float outer_radius = radius + thickness / 2.0f;
    if (inner_radius < 0) inner_radius = 0;
    if (dist < inner_radius || dist > outer_radius) return false;

    // The drawn sweep runs from start_angle to end_angle (either direction), as rebuildVertices
    const float span = end_angle - start_angle;
    if (std::abs(span) >= 360.0f) return true;
    const float angle = std::atan2(local.y, local.x) * 180.0f / static_cast<float>(M_PI);
    float t = std::fmod(span >= 0 ? angle - start_angle : start_angle - angle, 360.0f);
    if (t < 0) t += 360.0f;
    return t <= std::abs(span);
}

mcrf::FloatRect UIArc::sectorBounds(mcrf::Vector2f c, float turn) const {
    float inner_radius = radius - thickness / 2.0f;
    const float outer_radius = radius + thickness / 2.0f;
    if (inner_radius < 0) inner_radius = 0;
    const float span = end_angle - start_angle;
    if (std::abs(span) >= 360.0f)
        return mcrf::FloatRect(c.x - outer_radius, c.y - outer_radius, 2 * outer_radius, 2 * outer_radius);
    const float a0 = std::min(start_angle, end_angle) + turn;
    const float a1 = std::max(start_angle, end_angle) + turn;
    const float d2r = static_cast<float>(M_PI) / 180.0f;
    mcrf::Vector2f lo(c), hi(c);
    bool first = true;
    auto add = [&](float deg, float r) {
        const mcrf::Vector2f p(c.x + r * std::cos(deg * d2r), c.y + r * std::sin(deg * d2r));
        if (first) { lo = hi = p; first = false; return; }
        lo.x = std::min(lo.x, p.x); lo.y = std::min(lo.y, p.y);
        hi.x = std::max(hi.x, p.x); hi.y = std::max(hi.y, p.y);
    };
    add(a0, inner_radius); add(a0, outer_radius);
    add(a1, inner_radius); add(a1, outer_radius);
    // the outer arc's extremes on the axes it sweeps across
    for (float k = std::ceil(a0 / 90.0f) * 90.0f; k <= a1; k += 90.0f) add(k, outer_radius);
    return mcrf::FloatRect(lo.x, lo.y, hi.x - lo.x, hi.y - lo.y);
}

mcrf::FloatRect UIArc::localBounds() const {
    return sectorBounds({0.f, 0.f}, 0.f);
}

// A sector turned about any pivot is the same sector about its moved centre, its angles
// turned by the rotation.
mcrf::FloatRect UIArc::drawnBounds() const {
    return sectorBounds(localToParentPoint({0.f, 0.f}), rotation);
}

// #812: the sector under an affine m, exactly, whatever m is (every chain today is a similarity,
// but nothing here assumes one, so there is no fallback branch). The sector is the points
// c + rho * m(cos t, sin t), rho in [inner, outer], t in the sweep. Each coordinate is linear in
// rho, so its extremes lie on the inner or outer edge; along the outer edge, x = a*cos t + b*sin t
// is extreme at t = atan2(b, a) (+180), y at atan2(d, c) (+180), where the outer radius wins
// (the coordinate there has the sign of its extreme). So the box is that of the four corners
// (inner and outer radius at both ends) and the outer edge's critical angles inside the sweep.
mcrf::FloatRect UIArc::boundsUnder(const mcrf::render::Affine2D& m) const {
    float inner_radius = radius - thickness / 2.0f;
    const float outer_radius = radius + thickness / 2.0f;
    if (inner_radius < 0) inner_radius = 0;
    const float span = end_angle - start_angle;
    const float d2r = static_cast<float>(M_PI) / 180.0f;
    const mcrf::Vector2f c = m.apply({0.f, 0.f});
    if (std::abs(span) >= 360.0f) {   // the whole ring: the outer ellipse's box
        const float hx = outer_radius * std::hypot(m.a, m.b), hy = outer_radius * std::hypot(m.c, m.d);
        return mcrf::FloatRect(c.x - hx, c.y - hy, 2 * hx, 2 * hy);
    }
    const float a0 = std::min(start_angle, end_angle);
    const float a1 = std::max(start_angle, end_angle);
    mcrf::Vector2f pts[4 + 8];
    size_t n = 0;
    auto at = [&](float deg, float r) {
        return mcrf::Vector2f(r * std::cos(deg * d2r), r * std::sin(deg * d2r));
    };
    pts[n++] = at(a0, inner_radius); pts[n++] = at(a0, outer_radius);
    pts[n++] = at(a1, inner_radius); pts[n++] = at(a1, outer_radius);
    // A sweep under 360 degrees holds at most two angles of each critical direction (180 apart).
    const float critical[2] = {std::atan2(m.b, m.a) / d2r, std::atan2(m.d, m.c) / d2r};
    for (float base : critical) {
        for (float k = std::ceil((a0 - base) / 180.0f) * 180.0f + base; k <= a1; k += 180.0f)
            pts[n++] = at(k, outer_radius);
    }
    return boxOfPoints(m, pts, n);
}

PyObjectsEnum UIArc::derived_type() {
    return PyObjectsEnum::UIARC;
}

mcrf::FloatRect UIArc::layoutBounds() const {
    float outer_radius = radius + thickness / 2.0f;
    return mcrf::FloatRect(
        center.x - outer_radius,
        center.y - outer_radius,
        outer_radius * 2,
        outer_radius * 2
    );
}

void UIArc::move(float dx, float dy) {
    center.x += dx;
    center.y += dy;
    position = center;
    vertices_dirty = true;
}

void UIArc::resize(float w, float h) {
    // Resize by adjusting radius to fit in the given dimensions
    radius = std::min(w, h) / 2.0f - thickness / 2.0f;
    if (radius < 0) radius = 0;
    vertices_dirty = true;
}

void UIArc::onPositionChanged() {
    // Sync center from position (for alignment system)
    center = position;
    vertices_dirty = true;
}

// Property setters. The shared names (x, y, pos, rotation, origin, opacity, z_index)
// are handled by UIDrawable (#426); an arc's pos is its center.
bool UIArc::setProperty(const std::string& name, float value) {
    if (name == "radius") {
        setRadius(value);
        markDirty();  // #144 - Content change
        return true;
    }
    else if (name == "start_angle") {
        setStartAngle(value);
        markDirty();  // #144 - Content change
        return true;
    }
    else if (name == "end_angle") {
        setEndAngle(value);
        markDirty();  // #144 - Content change
        return true;
    }
    else if (name == "thickness") {
        setThickness(value);
        markDirty();  // #144 - Content change
        return true;
    }
    return UIDrawable::setProperty(name, value);
}

bool UIArc::setProperty(const std::string& name, const mcrf::Color& value) {
    if (name == "color") {
        setColor(value);
        markDirty();  // #144 - Content change
        return true;
    }
    return UIDrawable::setProperty(name, value);
}

bool UIArc::setProperty(const std::string& name, const mcrf::Vector2f& value) {
    if (name == "center") {
        setCenter(value);
        markCompositeDirty();  // #144 - Position change, texture still valid
        return true;
    }
    return UIDrawable::setProperty(name, value);
}

bool UIArc::getProperty(const std::string& name, float& value) const {
    if (name == "radius") {
        value = radius;
        return true;
    }
    else if (name == "start_angle") {
        value = start_angle;
        return true;
    }
    else if (name == "end_angle") {
        value = end_angle;
        return true;
    }
    else if (name == "thickness") {
        value = thickness;
        return true;
    }
    return UIDrawable::getProperty(name, value);
}

bool UIArc::getProperty(const std::string& name, mcrf::Color& value) const {
    if (name == "color") {
        value = color;
        return true;
    }
    return UIDrawable::getProperty(name, value);
}

bool UIArc::getProperty(const std::string& name, mcrf::Vector2f& value) const {
    if (name == "center") {
        value = center;
        return true;
    }
    return UIDrawable::getProperty(name, value);
}

bool UIArc::hasProperty(const std::string& name) const {
    if (name == "radius" || name == "start_angle" || name == "end_angle" ||
        name == "thickness" || name == "color" || name == "center") {
        return true;
    }
    return UIDrawable::hasProperty(name);
}

// Python API implementation
PyObject* UIArc::get_center(PyUIArcObject* self, void* closure) {
    auto center = self->data->getCenter();
    auto type = &mcrfpydef::PyVectorType;
    PyObject* result = PyObject_CallFunction((PyObject*)type, "ff", center.x, center.y);
    return result;
}

int UIArc::set_center(PyUIArcObject* self, PyObject* value, void* closure) {
    mcrf::Vector2f center;
    if (!mcrf::to_vector2f(value, center, "center")) return -1;
    self->data->setCenter(center);
    self->data->markCompositeDirty(); // #291: position change
    return 0;
}

PyObject* UIArc::get_radius(PyUIArcObject* self, void* closure) {
    return PyFloat_FromDouble(self->data->getRadius());
}

int UIArc::set_radius(PyUIArcObject* self, PyObject* value, void* closure) {
    float v_ = 0.0f;
    if (!mcrf::to_float(value, v_, "radius")) return -1;
    self->data->setRadius(v_);
    self->data->markDirty(); // #291: visual change
    return 0;
}

PyObject* UIArc::get_start_angle(PyUIArcObject* self, void* closure) {
    return PyFloat_FromDouble(self->data->getStartAngle());
}

int UIArc::set_start_angle(PyUIArcObject* self, PyObject* value, void* closure) {
    float v_ = 0.0f;
    if (!mcrf::to_float(value, v_, "start_angle")) return -1;
    self->data->setStartAngle(v_);
    self->data->markDirty(); // #291: visual change
    return 0;
}

PyObject* UIArc::get_end_angle(PyUIArcObject* self, void* closure) {
    return PyFloat_FromDouble(self->data->getEndAngle());
}

int UIArc::set_end_angle(PyUIArcObject* self, PyObject* value, void* closure) {
    float v_ = 0.0f;
    if (!mcrf::to_float(value, v_, "end_angle")) return -1;
    self->data->setEndAngle(v_);
    self->data->markDirty(); // #291: visual change
    return 0;
}

PyObject* UIArc::get_color(PyUIArcObject* self, void* closure) {
    auto color = self->data->getColor();
    auto type = &mcrfpydef::PyColorType;
    PyObject* args = Py_BuildValue("(iiii)", color.r, color.g, color.b, color.a);
    PyObject* obj = PyObject_CallObject((PyObject*)type, args);
    Py_DECREF(args);
    return obj;
}

int UIArc::set_color(PyUIArcObject* self, PyObject* value, void* closure) {
    mcrf::Color color;
    if (!PyColor::to_color(value, color)) return -1;  // #450
    self->data->setColor(color);
    self->data->markDirty(); // #291: color change
    return 0;
}

PyObject* UIArc::get_thickness(PyUIArcObject* self, void* closure) {
    return PyFloat_FromDouble(self->data->getThickness());
}

int UIArc::set_thickness(PyUIArcObject* self, PyObject* value, void* closure) {
    float v_ = 0.0f;
    if (!mcrf::to_float(value, v_, "thickness")) return -1;
    self->data->setThickness(v_);
    self->data->markDirty(); // #291: visual change
    return 0;
}

// Required typedef for UIDRAWABLE_GETSETTERS and UIDRAWABLE_METHODS macro templates
typedef PyUIArcObject PyObjectType;

PyGetSetDef UIArc::getsetters[] = {
    {"center", (getter)UIArc::get_center, (setter)UIArc::set_center,
     MCRF_PROPERTY(center, "Center position of the arc (Vector)."), NULL},
    {"radius", (getter)UIArc::get_radius, (setter)UIArc::set_radius,
     MCRF_PROPERTY(radius, "Arc radius in pixels (float)."), NULL},
    {"start_angle", (getter)UIArc::get_start_angle, (setter)UIArc::set_start_angle,
     MCRF_PROPERTY(start_angle, "Starting angle in degrees (float)."), NULL},
    {"end_angle", (getter)UIArc::get_end_angle, (setter)UIArc::set_end_angle,
     MCRF_PROPERTY(end_angle, "Ending angle in degrees (float)."), NULL},
    {"color", (getter)UIArc::get_color, (setter)UIArc::set_color,
     MCRF_PROPERTY(color, "Arc fill color (Color)."), NULL},
    {"thickness", (getter)UIArc::get_thickness, (setter)UIArc::set_thickness,
     MCRF_PROPERTY(thickness, "Line thickness in pixels (float)."), NULL},
    {"on_click", (getter)UIDrawable::get_click, (setter)UIDrawable::set_click,
     MCRF_PROPERTY(on_click, MCRF_DOC_ON_CLICK), (void*)PyObjectsEnum::UIARC},
    {"z_index", (getter)UIDrawable::get_int, (setter)UIDrawable::set_int,
     MCRF_PROPERTY(z_index, "Z-order for rendering (int, lower values rendered first)."), (void*)PyObjectsEnum::UIARC},
    {"name", (getter)UIDrawable::get_name, (setter)UIDrawable::set_name,
     MCRF_PROPERTY(name, "Name for finding this element (str)."), (void*)PyObjectsEnum::UIARC},
    {"pos", (getter)UIDrawable::get_pos, (setter)UIDrawable::set_pos,
     MCRF_PROPERTY(pos, "Position as a Vector (same as center)."), (void*)PyObjectsEnum::UIARC},
    {"x", (getter)UIDrawable::get_float_member, (setter)UIDrawable::set_float_member,
     MCRF_PROPERTY(x, "X coordinate of the center (float)."),
     (void*)((intptr_t)PyObjectsEnum::UIARC << 8 | 0)},
    {"y", (getter)UIDrawable::get_float_member, (setter)UIDrawable::set_float_member,
     MCRF_PROPERTY(y, "Y coordinate of the center (float)."),
     (void*)((intptr_t)PyObjectsEnum::UIARC << 8 | 1)},
    {"grid_pos", (getter)UIDrawable::get_grid_pos, (setter)UIDrawable::set_grid_pos,
     MCRF_PROPERTY(grid_pos, "Position in grid tile coordinates (Vector, only when parent is Grid)."), (void*)PyObjectsEnum::UIARC},
    {"grid_size", (getter)UIDrawable::get_grid_size, (setter)UIDrawable::set_grid_size,
     MCRF_PROPERTY(grid_size, "Size in grid tile coordinates (Vector, only when parent is Grid)."), (void*)PyObjectsEnum::UIARC},
    UIDRAWABLE_GETSETTERS,
    UIDRAWABLE_PARENT_GETSETTERS(PyObjectsEnum::UIARC),
    UIDRAWABLE_ALIGNMENT_GETSETTERS(PyObjectsEnum::UIARC),
    UIDRAWABLE_ROTATION_GETSETTERS(PyObjectsEnum::UIARC),
    {NULL}
};

PyMethodDef UIArc_methods[] = {
    UIDRAWABLE_METHODS,
    {NULL}
};

PyObject* UIArc::repr(PyUIArcObject* self) {
    std::ostringstream oss;
    if (!self->data) {
        oss << "<Arc (invalid internal object)>";
    } else {
        auto center = self->data->getCenter();
        auto color = self->data->getColor();
        oss << "<Arc center=(" << center.x << ", " << center.y << ") "
            << "radius=" << self->data->getRadius() << " "
            << "angles=(" << self->data->getStartAngle() << ", " << self->data->getEndAngle() << ") "
            << "color=(" << (int)color.r << ", " << (int)color.g << ", "
            << (int)color.b << ", " << (int)color.a << ")>";
    }
    std::string repr_str = oss.str();
    return PyUnicode_DecodeUTF8(repr_str.c_str(), repr_str.size(), "replace");
}

int UIArc::init(PyUIArcObject* self, PyObject* args, PyObject* kwds) {
    // Arguments
    PyObject* center_obj = nullptr;
    double radius = 0.0f;
    double start_angle = 0.0f;
    double end_angle = 90.0f;
    PyObject* color_obj = nullptr;
    double thickness = 1.0f;
    PyObject* click_handler = nullptr;
    int visible = 1;
    double opacity = 1.0f;
    int z_index = 0;
    const char* name = nullptr;
    PyObject* align_obj = nullptr;  // Alignment enum or None
    double margin = 0.0f;
    double horiz_margin = -1.0f;
    double vert_margin = -1.0f;
    PyObject* parent_obj = nullptr;  // Auto-attach parent (Frame, Scene, or Grid)

    static const char* kwlist[] = {
        "center", "radius", "start_angle", "end_angle", "color", "thickness",
        "on_click", "visible", "opacity", "z_index", "name",
        "align", "margin", "horiz_margin", "vert_margin",
        "parent",
        nullptr
    };

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OdddOdOidizOdddO", const_cast<char**>(kwlist),
                                     &center_obj, &radius, &start_angle, &end_angle,
                                     &color_obj, &thickness,
                                     &click_handler, &visible, &opacity, &z_index, &name,
                                     &align_obj, &margin, &horiz_margin, &vert_margin,
                                     &parent_obj)) {
        return -1;
    }

    // #540 item 12: nan / inf are errors for every float argument (center is checked below)
    if (!mcrf::require_finite(radius, "radius") || !mcrf::require_finite(start_angle, "start_angle") ||
        !mcrf::require_finite(end_angle, "end_angle") || !mcrf::require_finite(thickness, "thickness") ||
        !mcrf::require_finite(opacity, "opacity") || !mcrf::require_finite(margin, "margin") ||
        !mcrf::require_finite(horiz_margin, "horiz_margin") || !mcrf::require_finite(vert_margin, "vert_margin")) {
        return -1;
    }

    // Parse center position
    mcrf::Vector2f center(0.0f, 0.0f);
    if (center_obj) {
        if (!mcrf::to_vector2f(center_obj, center, "center")) return -1;
    }

    // Parse color
    mcrf::Color color = mcrf::Color::White;
    if (color_obj && color_obj != Py_None) {
        if (!PyColor::to_color(color_obj, color)) return -1;  // #450
    }

    // Set values
    self->data->setCenter(center);
    self->data->setRadius(radius);
    self->data->setStartAngle(start_angle);
    self->data->setEndAngle(end_angle);
    self->data->setColor(color);
    self->data->setThickness(thickness);

    // Handle common UIDrawable properties
    if (click_handler && click_handler != Py_None) {
        if (!PyCallable_Check(click_handler)) {
            PyErr_SetString(PyExc_TypeError, "on_click must be callable");
            return -1;
        }
        self->data->click_register(click_handler);
    }

    self->data->assignVisible(visible != 0);
    self->data->assignOpacity(opacity);  // the setter's clamp, not a raw store (#540)
    self->data->initZIndex(z_index, args, kwds, kwlist);  // #552

    if (name) {
        self->data->name = name;
    }

    // Process alignment arguments
    UIDRAWABLE_PROCESS_ALIGNMENT(self->data, align_obj, margin, horiz_margin, vert_margin);

    // Register in Python object cache
    if (mcrf::register_wrapper(self->data->serial_number, (PyObject*)self) < 0) return -1;

    // #184: Check if this is a Python subclass (for callback method support)
    self->data->is_python_subclass = (PyObject*)Py_TYPE(self) != (PyObject*)&mcrfpydef::PyUIArcType;

    // Auto-attach to parent's children collection if parent= was supplied
    UIDRAWABLE_ATTACH_TO_PARENT(parent_obj, self);

    return 0;
}
