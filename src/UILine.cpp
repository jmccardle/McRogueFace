#include "UILine.h"
#include "PyWrap.h"
#include "GameEngine.h"
#include "McRFPy_API.h"
#include "McRFPy_Doc.h"
#include "PyVector.h"
#include "PyColor.h"
#include "PythonObjectCache.h"
#include "PyAlignment.h"
#include "UIFrame.h"          // parent= kwarg: Frame parent type
#include "UICaption.h"        // parent= kwarg: needed for ATTACH macro instantiation
#include "PyGridData.h"           // parent= kwarg: Grid/GridView parent type
#include "PySceneObject.h"    // parent= kwarg: Scene parent type
#include <cmath>
#include <algorithm>

UILine::UILine()
    : start_pos(0.0f, 0.0f),
      end_pos(0.0f, 0.0f),
      color(sf::Color::White),
      thickness(1.0f),
      vertices(sf::TriangleStrip, 4),
      vertices_dirty(true)
{
    position = sf::Vector2f(0.0f, 0.0f);
}

UILine::UILine(sf::Vector2f start, sf::Vector2f end, float thickness, sf::Color color)
    : start_pos(start),
      end_pos(end),
      color(color),
      thickness(thickness),
      vertices(sf::TriangleStrip, 4),
      vertices_dirty(true)
{
    // Set position to the midpoint for consistency with other UIDrawables
    position = (start + end) / 2.0f;
}

UILine::UILine(const UILine& other)
    : UIDrawable(other),
      start_pos(other.start_pos),
      end_pos(other.end_pos),
      color(other.color),
      thickness(other.thickness),
      vertices(sf::TriangleStrip, 4),
      vertices_dirty(true)
{
}

UILine& UILine::operator=(const UILine& other) {
    if (this != &other) {
        UIDrawable::operator=(other);
        start_pos = other.start_pos;
        end_pos = other.end_pos;
        color = other.color;
        thickness = other.thickness;
        vertices_dirty = true;
    }
    return *this;
}

UILine::UILine(UILine&& other) noexcept
    : UIDrawable(std::move(other)),
      start_pos(other.start_pos),
      end_pos(other.end_pos),
      color(other.color),
      thickness(other.thickness),
      vertices(std::move(other.vertices)),
      vertices_dirty(other.vertices_dirty)
{
}

UILine& UILine::operator=(UILine&& other) noexcept {
    if (this != &other) {
        UIDrawable::operator=(std::move(other));
        start_pos = other.start_pos;
        end_pos = other.end_pos;
        color = other.color;
        thickness = other.thickness;
        vertices = std::move(other.vertices);
        vertices_dirty = other.vertices_dirty;
    }
    return *this;
}

void UILine::updateVertices() const {
    if (!vertices_dirty) return;

    // Calculate direction and perpendicular
    sf::Vector2f direction = end_pos - start_pos;
    float length = std::sqrt(direction.x * direction.x + direction.y * direction.y);

    if (length < 0.0001f) {
        // Zero-length line - make a small dot
        float half = thickness / 2.0f;
        vertices[0].position = start_pos + sf::Vector2f(-half, -half);
        vertices[1].position = start_pos + sf::Vector2f(half, -half);
        vertices[2].position = start_pos + sf::Vector2f(-half, half);
        vertices[3].position = start_pos + sf::Vector2f(half, half);
    } else {
        // Normalize direction
        direction /= length;

        // Perpendicular vector
        sf::Vector2f perpendicular(-direction.y, direction.x);
        perpendicular *= thickness / 2.0f;

        // Create a quad (triangle strip) for the thick line
        vertices[0].position = start_pos + perpendicular;
        vertices[1].position = start_pos - perpendicular;
        vertices[2].position = end_pos + perpendicular;
        vertices[3].position = end_pos - perpendicular;
    }

    // Set colors
    for (int i = 0; i < 4; ++i) {
        vertices[i].color = color;
    }

    vertices_dirty = false;
}

void UILine::render(sf::Vector2f offset, sf::RenderTarget& target) {
    if (!visible) return;

    updateVertices();

    // Apply opacity to color
    sf::Color render_color = color;
    render_color.a = static_cast<sf::Uint8>(color.a * opacity);

    // Use ConvexShape to draw the line as a quad
    sf::ConvexShape line_shape(4);
    // Vertices are: 0=start+perp, 1=start-perp, 2=end+perp, 3=end-perp
    // ConvexShape needs points in clockwise/counter-clockwise order
    // #692 (Review B2): the points stay in unrotated parent coordinates and drawTransform()
    // turns them about pos + origin; the parent offset is applied outside the rotation.
    line_shape.setPoint(0, vertices[0].position);  // start + perp
    line_shape.setPoint(1, vertices[2].position);  // end + perp
    line_shape.setPoint(2, vertices[3].position);  // end - perp
    line_shape.setPoint(3, vertices[1].position);  // start - perp
    line_shape.setFillColor(render_color);
    line_shape.setOutlineThickness(0);

    target.draw(line_shape, drawTransform(offset));
}

UIDrawable* UILine::click_at(sf::Vector2f point) {
    // #730: only a drawable that handles clicks (a property callable or a subclass method)
    if (!(inputInterest() & mcrf::inputBit(mcrf::InputKind::MouseButton))) return nullptr;

    // #692: the quad where it is drawn (UIDrawable::localToParent)
    return containsLocal(parentToLocal(point)) ? this : nullptr;
}

PyObjectsEnum UILine::derived_type() {
    return PyObjectsEnum::UILINE;
}

void UILine::localQuad(sf::Vector2f out[4]) const {
    const sf::Vector2f a = start_pos - position, b = end_pos - position;
    const sf::Vector2f direction = b - a;
    const float length = std::sqrt(direction.x * direction.x + direction.y * direction.y);
    const float half = thickness / 2.0f;
    if (length < 0.0001f) {   // zero-length: updateVertices draws a square dot at start
        out[0] = a + sf::Vector2f(-half, -half);
        out[1] = a + sf::Vector2f(half, -half);
        out[2] = a + sf::Vector2f(half, half);
        out[3] = a + sf::Vector2f(-half, half);
        return;
    }
    const sf::Vector2f perp = sf::Vector2f(-direction.y, direction.x) * (half / length);
    out[0] = a + perp;
    out[1] = b + perp;
    out[2] = b - perp;
    out[3] = a - perp;
}

// #668: the box the drawn quad covers (the endpoints widened by thickness/2 across the
// line, the same corners updateVertices() builds), in local space.
sf::FloatRect UILine::localBounds() const {
    sf::Vector2f q[4];
    localQuad(q);
    sf::Vector2f lo = q[0], hi = q[0];
    for (int i = 1; i < 4; ++i) {
        lo.x = std::min(lo.x, q[i].x); lo.y = std::min(lo.y, q[i].y);
        hi.x = std::max(hi.x, q[i].x); hi.y = std::max(hi.y, q[i].y);
    }
    return sf::FloatRect(lo.x, lo.y, hi.x - lo.x, hi.y - lo.y);
}

bool UILine::containsLocal(sf::Vector2f local) const {
    const sf::Vector2f a = start_pos - position, b = end_pos - position;
    const sf::Vector2f direction = b - a;
    const float length = std::sqrt(direction.x * direction.x + direction.y * direction.y);
    const float half = thickness / 2.0f;
    const sf::Vector2f d = local - a;
    if (length < 0.0001f) return std::abs(d.x) <= half && std::abs(d.y) <= half;
    const sf::Vector2f u = direction / length;
    const float along = d.x * u.x + d.y * u.y;
    const float across = -d.x * u.y + d.y * u.x;
    return along >= 0.0f && along <= length && std::abs(across) <= half;
}

sf::FloatRect UILine::layoutBounds() const {
    sf::FloatRect b = localBounds();
    b.left += position.x;
    b.top += position.y;
    return b;
}

sf::FloatRect UILine::drawnBounds() const {
    sf::Vector2f q[4];
    localQuad(q);
    return boundsOfLocalPoints(q, 4);
}

void UILine::move(float dx, float dy) {
    start_pos.x += dx;
    start_pos.y += dy;
    end_pos.x += dx;
    end_pos.y += dy;
    position.x += dx;
    position.y += dy;
    vertices_dirty = true;
}

void UILine::resize(float w, float h) {
    // For a line, resize adjusts the end point relative to start
    setEnd(start_pos + sf::Vector2f(w, h));
}

void UILine::onPositionChanged() {
    // position was assigned: translate both endpoints so the midpoint lands on it
    const sf::Vector2f delta = position - (start_pos + end_pos) / 2.0f;
    start_pos += delta;
    end_pos += delta;
    vertices_dirty = true;
}

// Animation property system. The shared names (x, y, pos, rotation, origin, opacity,
// z_index) are handled by UIDrawable (#426); a line's pos is its midpoint.
bool UILine::setProperty(const std::string& name, float value) {
    if (name == "thickness") {
        setThickness(value);
        markDirty();  // #144 - Content change
        return true;
    }
    return UIDrawable::setProperty(name, value);
}

bool UILine::setProperty(const std::string& name, const sf::Color& value) {
    if (name == "color") {
        setColor(value);
        markDirty();  // #144 - Content change
        return true;
    }
    return UIDrawable::setProperty(name, value);
}

bool UILine::setProperty(const std::string& name, const sf::Vector2f& value) {
    if (name == "start") {
        setStart(value);
        markDirty();  // #144 - Content change
        return true;
    }
    else if (name == "end") {
        setEnd(value);
        markDirty();  // #144 - Content change
        return true;
    }
    return UIDrawable::setProperty(name, value);
}

bool UILine::getProperty(const std::string& name, float& value) const {
    if (name == "thickness") {
        value = thickness;
        return true;
    }
    return UIDrawable::getProperty(name, value);
}

bool UILine::getProperty(const std::string& name, sf::Color& value) const {
    if (name == "color") {
        value = color;
        return true;
    }
    return UIDrawable::getProperty(name, value);
}

bool UILine::getProperty(const std::string& name, sf::Vector2f& value) const {
    if (name == "start") {
        value = start_pos;
        return true;
    }
    else if (name == "end") {
        value = end_pos;
        return true;
    }
    return UIDrawable::getProperty(name, value);
}

bool UILine::hasProperty(const std::string& name) const {
    if (name == "thickness" || name == "color" || name == "start" || name == "end") {
        return true;
    }
    return UIDrawable::hasProperty(name);
}

// Python API implementation
PyObject* UILine::get_start(PyUILineObject* self, void* closure) {
    auto vec = self->data->getStart();
    auto type = &mcrfpydef::PyVectorType;
    auto obj = (PyVectorObject*)type->tp_alloc(type, 0);
    if (obj) {
        obj->data = vec;
    }
    return (PyObject*)obj;
}

int UILine::set_start(PyUILineObject* self, PyObject* value, void* closure) {
    sf::Vector2f start;
    if (!mcrf::to_vector2f(value, start, "start")) return -1;
    self->data->setStart(start);
    self->data->markDirty(); // #291: visual change
    return 0;
}

PyObject* UILine::get_end(PyUILineObject* self, void* closure) {
    auto vec = self->data->getEnd();
    auto type = &mcrfpydef::PyVectorType;
    auto obj = (PyVectorObject*)type->tp_alloc(type, 0);
    if (obj) {
        obj->data = vec;
    }
    return (PyObject*)obj;
}

int UILine::set_end(PyUILineObject* self, PyObject* value, void* closure) {
    sf::Vector2f end;
    if (!mcrf::to_vector2f(value, end, "end")) return -1;
    self->data->setEnd(end);
    self->data->markDirty(); // #291: visual change
    return 0;
}

PyObject* UILine::get_color(PyUILineObject* self, void* closure) {
    auto color = self->data->getColor();
    auto type = &mcrfpydef::PyColorType;
    PyObject* args = Py_BuildValue("(iiii)", color.r, color.g, color.b, color.a);
    PyObject* obj = PyObject_CallObject((PyObject*)type, args);
    Py_DECREF(args);
    return obj;
}

int UILine::set_color(PyUILineObject* self, PyObject* value, void* closure) {
    sf::Color color;
    if (!PyColor::to_color(value, color)) return -1;  // #450
    self->data->setColor(color);
    self->data->markDirty(); // #291: color change
    return 0;
}

PyObject* UILine::get_thickness(PyUILineObject* self, void* closure) {
    return PyFloat_FromDouble(self->data->getThickness());
}

int UILine::set_thickness(PyUILineObject* self, PyObject* value, void* closure) {
    float thickness;
    if (!mcrf::to_float(value, thickness, "thickness")) return -1;

    if (thickness < 0.0f) {
        PyErr_SetString(PyExc_ValueError, "thickness must be non-negative");
        return -1;
    }

    self->data->setThickness(thickness);
    self->data->markDirty(); // #291: visual change
    return 0;
}

// Define the Python type alias for macros
typedef PyUILineObject PyObjectType;

// Method definitions
PyMethodDef UILine_methods[] = {
    UIDRAWABLE_METHODS,
    {NULL}  // Sentinel
};

PyGetSetDef UILine::getsetters[] = {
    {"start", (getter)UILine::get_start, (setter)UILine::set_start,
     MCRF_PROPERTY(start, "Starting point of the line as a Vector."), NULL},
    {"end", (getter)UILine::get_end, (setter)UILine::set_end,
     MCRF_PROPERTY(end, "Ending point of the line as a Vector."), NULL},
    {"color", (getter)UILine::get_color, (setter)UILine::set_color,
     MCRF_PROPERTY(color, "Line color as a Color object."), NULL},
    {"thickness", (getter)UILine::get_thickness, (setter)UILine::set_thickness,
     MCRF_PROPERTY(thickness, "Line thickness in pixels."), NULL},
    {"on_click", (getter)UIDrawable::get_click, (setter)UIDrawable::set_click,
     MCRF_PROPERTY(on_click, "Callable executed when line is clicked. Function receives (pos: Vector, button: MouseButton, action: InputState)."),
     (void*)PyObjectsEnum::UILINE},
    {"z_index", (getter)UIDrawable::get_int, (setter)UIDrawable::set_int,
     MCRF_PROPERTY(z_index, "Z-order for rendering (lower values rendered first)."),
     (void*)PyObjectsEnum::UILINE},
    {"name", (getter)UIDrawable::get_name, (setter)UIDrawable::set_name,
     MCRF_PROPERTY(name, "Name for finding this element."),
     (void*)PyObjectsEnum::UILINE},
    {"pos", (getter)UIDrawable::get_pos, (setter)UIDrawable::set_pos,
     MCRF_PROPERTY(pos, "Midpoint of the line (Vector). Assigning it moves both endpoints."),
     (void*)PyObjectsEnum::UILINE},
    {"x", (getter)UIDrawable::get_float_member, (setter)UIDrawable::set_float_member,
     MCRF_PROPERTY(x, "X coordinate of the midpoint (float)."),
     (void*)((intptr_t)PyObjectsEnum::UILINE << 8 | 0)},
    {"y", (getter)UIDrawable::get_float_member, (setter)UIDrawable::set_float_member,
     MCRF_PROPERTY(y, "Y coordinate of the midpoint (float)."),
     (void*)((intptr_t)PyObjectsEnum::UILINE << 8 | 1)},
    {"grid_pos", (getter)UIDrawable::get_grid_pos, (setter)UIDrawable::set_grid_pos,
     MCRF_PROPERTY(grid_pos, "Position in grid tile coordinates (Vector, only when parent is Grid)."),
     (void*)PyObjectsEnum::UILINE},
    {"grid_size", (getter)UIDrawable::get_grid_size, (setter)UIDrawable::set_grid_size,
     MCRF_PROPERTY(grid_size, "Size in grid tile coordinates (Vector, only when parent is Grid)."),
     (void*)PyObjectsEnum::UILINE},
    UIDRAWABLE_GETSETTERS,
    UIDRAWABLE_PARENT_GETSETTERS(PyObjectsEnum::UILINE),
    UIDRAWABLE_ALIGNMENT_GETSETTERS(PyObjectsEnum::UILINE),
    UIDRAWABLE_ROTATION_GETSETTERS(PyObjectsEnum::UILINE),
    {NULL}
};

PyObject* UILine::repr(PyUILineObject* self) {
    std::ostringstream ss;
    if (!self->data) {
        ss << "<Line (invalid internal object)>";
    } else {
        auto start = self->data->getStart();
        auto end = self->data->getEnd();
        auto color = self->data->getColor();
        ss << "<Line start=(" << start.x << ", " << start.y << ") "
           << "end=(" << end.x << ", " << end.y << ") "
           << "thickness=" << self->data->getThickness() << " "
           << "color=(" << (int)color.r << ", " << (int)color.g << ", "
           << (int)color.b << ", " << (int)color.a << ")>";
    }
    std::string repr_str = ss.str();
    return PyUnicode_DecodeUTF8(repr_str.c_str(), repr_str.size(), "replace");
}

int UILine::init(PyUILineObject* self, PyObject* args, PyObject* kwds) {
    // Arguments
    PyObject* start_obj = nullptr;
    PyObject* end_obj = nullptr;
    double thickness = 1.0f;
    PyObject* color_obj = nullptr;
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
        "start", "end", "thickness", "color",
        "on_click", "visible", "opacity", "z_index", "name",
        "align", "margin", "horiz_margin", "vert_margin",
        "parent",
        nullptr
    };

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OOdOOidizOdddO", const_cast<char**>(kwlist),
                                     &start_obj, &end_obj, &thickness, &color_obj,
                                     &click_handler, &visible, &opacity, &z_index, &name,
                                     &align_obj, &margin, &horiz_margin, &vert_margin,
                                     &parent_obj)) {
        return -1;
    }

    // #540 item 12: nan / inf are errors for every float argument (start / end are checked below)
    if (!mcrf::require_finite(thickness, "thickness") || !mcrf::require_finite(opacity, "opacity") ||
        !mcrf::require_finite(margin, "margin") || !mcrf::require_finite(horiz_margin, "horiz_margin") ||
        !mcrf::require_finite(vert_margin, "vert_margin")) {
        return -1;
    }

    // Parse start position
    sf::Vector2f start(0.0f, 0.0f);
    if (start_obj && !mcrf::to_vector2f(start_obj, start, "start")) return -1;

    // Parse end position
    sf::Vector2f end(0.0f, 0.0f);
    if (end_obj && !mcrf::to_vector2f(end_obj, end, "end")) return -1;

    // Parse color
    sf::Color color = sf::Color::White;
    if (color_obj && color_obj != Py_None) {
        if (!PyColor::to_color(color_obj, color)) return -1;  // #450
    }

    // Validate thickness
    if (thickness < 0.0f) {
        PyErr_SetString(PyExc_ValueError, "thickness must be non-negative");
        return -1;
    }

    // Create the line
    self->data = std::make_shared<UILine>(start, end, thickness, color);
    self->data->visible = visible;
    self->data->assignOpacity(opacity);  // the setter's clamp, not a raw store (#540)
    self->data->initZIndex(z_index, args, kwds, kwlist);  // #552

    if (name) {
        self->data->name = std::string(name);
    }

    // Process alignment arguments
    UIDRAWABLE_PROCESS_ALIGNMENT(self->data, align_obj, margin, horiz_margin, vert_margin);

    // Handle click handler
    if (click_handler && click_handler != Py_None) {
        if (!PyCallable_Check(click_handler)) {
            PyErr_SetString(PyExc_TypeError, "on_click must be callable");
            return -1;
        }
        self->data->click_register(click_handler);
    }

    // Never reset weakreflist here: tp_new zero-fills it, and a re-run __init__ would
    // orphan the wrapper cache's weak reference (a use-after-free, #468).

    // Register in Python object cache
    if (mcrf::register_wrapper(self->data->serial_number, (PyObject*)self) < 0) return -1;

    // #184: Check if this is a Python subclass (for callback method support)
    self->data->is_python_subclass = (PyObject*)Py_TYPE(self) != (PyObject*)&mcrfpydef::PyUILineType;

    // Auto-attach to parent's children collection if parent= was supplied
    UIDRAWABLE_ATTACH_TO_PARENT(parent_obj, self);

    return 0;
}
