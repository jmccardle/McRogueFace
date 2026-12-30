#pragma once
#include "Common.h"
#include "Python.h"

// Singleton mouse state object
typedef struct {
    PyObject_HEAD
    // Track state for properties the platform has no getter for
    bool cursor_visible;
    bool cursor_grabbed;
} PyMouseObject;

class PyMouse
{
public:
    // Python getters - query real-time mouse state via the platform (platform/Platform.h)
    static PyObject* get_x(PyObject* self, void* closure);
    static PyObject* get_y(PyObject* self, void* closure);
    static PyObject* get_pos(PyObject* self, void* closure);
    static PyObject* get_desktop_pos(PyObject* self, void* closure);   // #732 S1

    // Button state getters
    static PyObject* get_left(PyObject* self, void* closure);
    static PyObject* get_right(PyObject* self, void* closure);
    static PyObject* get_middle(PyObject* self, void* closure);

    // Cursor visibility/grab (read-write, tracked internally)
    static PyObject* get_visible(PyObject* self, void* closure);
    static int set_visible(PyObject* self, PyObject* value, void* closure);
    static PyObject* get_grabbed(PyObject* self, void* closure);
    static PyObject* get_capture(PyObject* self, void* closure);   // #590
    static int set_grabbed(PyObject* self, PyObject* value, void* closure);

    static PyObject* repr(PyObject* obj);
    static PyObject* create();   // #829: the one instance (the type has no tp_new)
    static PyGetSetDef getsetters[];
};

namespace mcrfpydef {
    inline PyTypeObject PyMouseType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.Mouse",
        .tp_basicsize = sizeof(PyMouseObject),
        .tp_itemsize = 0,
        .tp_repr = PyMouse::repr,
        .tp_flags = Py_TPFLAGS_DEFAULT,
        .tp_doc = PyDoc_STR("Mouse state singleton for reading button/position state and controlling cursor visibility"),
        .tp_getset = PyMouse::getsetters,
        .tp_new = nullptr,   // the singleton only (#829); McRFPy_API makes it with PyMouse::create()
    };
}
