#pragma once
// PyMetrics.h -- mcrfpy.metrics, mcrfpy.Metrics (#822): the engine's counters, one live read-only
// property each. One table (PyMetrics.cpp) makes both these properties and get_metrics()'s dict,
// so the two have the same names, values and types. The type has no constructor: mcrfpy.metrics
// is the one instance, made when mcrfpy is.

#include "Common.h"
#include "Python.h"

typedef struct {
    PyObject_HEAD
} PyMetricsObject;

class PyMetrics
{
public:
    // The singleton (a new one: mcrfpy keeps the module attribute). New reference.
    static PyObject* create();
    // get_metrics(): a new dict, one key per row of the table, in table order. New reference.
    static PyObject* as_dict();
    static PyObject* repr(PyObject* self);
    // One entry per row of the table, filled from it (PyMetrics.cpp), then the sentinel.
    static PyGetSetDef getsetters[];
};

namespace mcrfpydef {
    inline PyTypeObject PyMetricsType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.Metrics",
        .tp_basicsize = sizeof(PyMetricsObject),
        .tp_itemsize = 0,
        .tp_repr = PyMetrics::repr,
        .tp_flags = Py_TPFLAGS_DEFAULT,
        .tp_doc = PyDoc_STR(
            "The engine's frame, clock and render counters, read live. Not constructed: "
            "mcrfpy.metrics is the one instance.\n\n"
            "Every attribute reads one counter, builds nothing, and has the name, value and type "
            "of the same key of mcrfpy.get_metrics() (which builds a dict of all of them). Each "
            "says its unit and whether it is live, the last completed frame's value, or a running "
            "total since start. Per-frame render values describe the last frame that was drawn: "
            "under headless step() nothing is drawn unless a screenshot is taken.\n\n"
            "Reading takes the GIL, as get_metrics() does. From another thread a frame may be "
            "between updates; read under mcrfpy.lock() for values of one settled frame.\n\n"
            "Example:\n"
            "    held_since = mcrfpy.metrics.current_frame   # at the key's PRESSED\n"
            "    held = mcrfpy.metrics.current_frame - held_since   # at its RELEASED\n"),
        .tp_getset = PyMetrics::getsetters,
        .tp_new = nullptr,   // the singleton only
    };
}
