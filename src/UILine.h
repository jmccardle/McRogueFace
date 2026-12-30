#pragma once
#include "Common.h"
#include "Python.h"
#include "structmember.h"
#include "UIDrawable.h"
#include "UIBase.h"
#include "PyDrawable.h"
#include "PyColor.h"
#include "PyVector.h"
#include "McRFPy_Doc.h"
#include "render/Geometry.h"   // #755 S3

// Forward declaration
class UILine;

// Python object structure
typedef struct {
    PyObject_HEAD
    std::shared_ptr<UILine> data;
    PyObject* weakreflist;
} PyUILineObject;

class UILine : public UIDrawable
{
private:
    mcrf::Vector2f start_pos;      // Starting point
    mcrf::Vector2f end_pos;        // Ending point
    mcrf::Color color;             // Line color
    float thickness;             // Line thickness in pixels

    // The drawn quad (#755 S3: was a ConvexShape made every frame), rebuilt when dirty: corners
    // start+perp, end+perp, end-perp, start-perp, in unrotated parent coordinates.
    mutable mcrf::render::ConvexShape quad{4};
    mutable bool vertices_dirty;

    void updateVertices() const;

public:
    UILine();
    UILine(mcrf::Vector2f start, mcrf::Vector2f end, float thickness = 1.0f, mcrf::Color color = mcrf::Color::White);

    // Copy constructor and assignment
    UILine(const UILine& other);
    UILine& operator=(const UILine& other);

    // Move constructor and assignment
    UILine(UILine&& other) noexcept;
    UILine& operator=(UILine&& other) noexcept;

    // UIDrawable interface
    void render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx) override;
    PyObjectsEnum derived_type() override;

    // Getters and setters
    mcrf::Vector2f getStart() const { return start_pos; }
    // A line's pos is its midpoint (#426): moving an endpoint moves pos, and assigning
    // pos translates both endpoints.
    void setStart(mcrf::Vector2f pos) { start_pos = pos; position = (start_pos + end_pos) / 2.0f; vertices_dirty = true; layoutChanged(); }  // #820

    mcrf::Vector2f getEnd() const { return end_pos; }
    void setEnd(mcrf::Vector2f pos) { end_pos = pos; position = (start_pos + end_pos) / 2.0f; vertices_dirty = true; layoutChanged(); }  // #820

    mcrf::Color getColor() const { return color; }
    void setColor(mcrf::Color c) { color = c; vertices_dirty = true; }

    float getThickness() const { return thickness; }
    void setThickness(float t) { thickness = t; vertices_dirty = true; layoutChanged(); }  // #820

    // Geometry (#692): local (0, 0) is the midpoint (pos); the shape is the drawn quad,
    // the segment widened by thickness / 2 on each side
    mcrf::FloatRect localBounds() const override;
    bool containsLocal(mcrf::Vector2f local) const override;
    mcrf::FloatRect layoutBounds() const override;   // the quad's box in parent space, unrotated
    mcrf::FloatRect drawnBounds() const override;    // the box of the quad's drawn corners
    mcrf::FloatRect boundsUnder(const mcrf::render::Affine2D& m) const override;   // #812: the quad's corners
    // The quad's corners (start+perp, end+perp, end-perp, start-perp), in local space
    void localQuad(mcrf::Vector2f out[4]) const;
    void move(float dx, float dy) override;
    void resize(float w, float h) override;
    void onPositionChanged() override;

    // Property system for animations
    bool setProperty(const std::string& name, float value) override;
    bool setProperty(const std::string& name, const mcrf::Color& value) override;
    bool setProperty(const std::string& name, const mcrf::Vector2f& value) override;
    bool getProperty(const std::string& name, float& value) const override;
    bool getProperty(const std::string& name, mcrf::Color& value) const override;
    bool getProperty(const std::string& name, mcrf::Vector2f& value) const override;

    bool hasProperty(const std::string& name) const override;

    // Python API
    static PyObject* get_start(PyUILineObject* self, void* closure);
    static int set_start(PyUILineObject* self, PyObject* value, void* closure);
    static PyObject* get_end(PyUILineObject* self, void* closure);
    static int set_end(PyUILineObject* self, PyObject* value, void* closure);
    static PyObject* get_color(PyUILineObject* self, void* closure);
    static int set_color(PyUILineObject* self, PyObject* value, void* closure);
    static PyObject* get_thickness(PyUILineObject* self, void* closure);
    static int set_thickness(PyUILineObject* self, PyObject* value, void* closure);

    static PyGetSetDef getsetters[];
    static PyObject* repr(PyUILineObject* self);
    static int init(PyUILineObject* self, PyObject* args, PyObject* kwds);
};

// Method definitions (extern to be defined in .cpp)
extern PyMethodDef UILine_methods[];

namespace mcrfpydef {
    inline PyTypeObject PyUILineType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.Line",
        .tp_basicsize = sizeof(PyUILineObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)[](PyObject* self) {
            PyUILineObject* obj = (PyUILineObject*)self;
            PyObject_GC_UnTrack(self);
            if (obj->weakreflist != NULL) {
                PyObject_ClearWeakRefs(self);
            }
            // Only unregister callbacks if we're the last owner (#251)
            if (obj->data && obj->data.use_count() <= 1) {
                obj->data->click_unregister();
                obj->data->on_enter_unregister();
                obj->data->on_exit_unregister();
                obj->data->on_move_unregister();
                obj->data->on_scroll_unregister();
                obj->data->focus_hooks_unregister();
            }
            obj->data.reset();
            Py_TYPE(self)->tp_free(self);
        },
        .tp_repr = (reprfunc)UILine::repr,
        .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE | Py_TPFLAGS_HAVE_GC,
        .tp_doc = PyDoc_STR(
            "Line(start=None, end=None, thickness=1.0, color=None, **kwargs)\n\n"
            "A line UI element for drawing straight lines between two points.\n\n"
            "Args:\n"
            "    start (tuple, optional): Starting point as (x, y). Default: (0, 0)\n"
            "    end (tuple, optional): Ending point as (x, y). Default: (0, 0)\n"
            "    thickness (float, optional): Line thickness in pixels. Default: 1.0\n"
            "    color (Color, optional): Line color. Default: White\n\n"
            "Keyword Args:\n"
            "    on_click (callable): Click handler. Default: None\n"
            "    visible (bool): Visibility state. Default: True\n"
            "    opacity (float): Opacity (0.0-1.0). Default: 1.0\n"
            "    z_index (int): Rendering order. Default: 0\n"
            "    name (str): Element name for finding. Default: None\n"
            "    align (Alignment): Alignment relative to parent. Default: None\n"
            "    margin (float): Margin from parent edge when aligned. Default: 0\n"
            "    horiz_margin (float): Horizontal margin override. Default: 0 (use margin)\n"
            "    vert_margin (float): Vertical margin override. Default: 0 (use margin)\n"
            MCRF_KWARG_PARENT "\n"
            "Attributes:\n"
            "    start (Vector): Starting point\n"
            "    end (Vector): Ending point\n"
            "    thickness (float): Line thickness\n"
            "    color (Color): Line color\n"
            "    visible (bool): Visibility state\n"
            "    opacity (float): Opacity value\n"
            "    z_index (int): Rendering order\n"
            "    name (str): Element name\n"
            "    align (Alignment): Alignment relative to parent (or None)\n"
            "    margin (float): General margin for alignment\n"
            "    horiz_margin (float): Horizontal margin override\n"
            "    vert_margin (float): Vertical margin override\n"
        ),
        // #441: only what this wrapper exclusively owns (UIDrawable::traverseWrapper).
        .tp_traverse = [](PyObject* self, visitproc visit, void* arg) -> int {
            return UIDrawable::traverseWrapper(self, ((PyUILineObject*)self)->data, visit, arg);
        },
        .tp_clear = [](PyObject* self) -> int {
            return UIDrawable::clearWrapper(self, ((PyUILineObject*)self)->data);
        },
        .tp_methods = UILine_methods,
        .tp_getset = UILine::getsetters,
        .tp_base = &mcrfpydef::PyDrawableType,
        .tp_init = (initproc)UILine::init,
        .tp_new = [](PyTypeObject* type, PyObject* args, PyObject* kwds) -> PyObject* {
            PyUILineObject* self = (PyUILineObject*)type->tp_alloc(type, 0);
            if (self) {
                self->data = std::make_shared<UILine>();
                self->weakreflist = nullptr;
            }
            return (PyObject*)self;
        }
    };
}
