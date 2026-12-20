#pragma once
#include "Common.h"
#include "Python.h"
#include "McRFPy_API.h"

typedef struct {
    PyObject_HEAD
    mcrf::Vector2f data;
} PyVectorObject;

class PyVector
{
public:
    mcrf::Vector2f data;
    PyVector(mcrf::Vector2f);
    PyVector();
    PyObject* pyObject();
    static mcrf::Vector2f fromPy(PyObject*);
    static mcrf::Vector2f fromPy(PyVectorObject*);
    static PyObject* repr(PyObject*);
    static Py_hash_t hash(PyObject*);
    static int init(PyVectorObject*, PyObject*, PyObject*);
    static PyObject* pynew(PyTypeObject* type, PyObject* args=NULL, PyObject* kwds=NULL);
    static PyObject* get_member(PyObject*, void*);
    static int set_member(PyObject*, PyObject*, void*);
    
    // Arithmetic operations
    static PyObject* add(PyObject*, PyObject*);
    static PyObject* subtract(PyObject*, PyObject*);
    static PyObject* multiply(PyObject*, PyObject*);
    static PyObject* divide(PyObject*, PyObject*);
    static PyObject* negative(PyObject*);
    static PyObject* absolute(PyObject*);
    static int bool_check(PyObject*);
    
    // Comparison operations
    static PyObject* richcompare(PyObject*, PyObject*, int);
    
    // Vector operations
    static PyObject* magnitude(PyVectorObject*, PyObject*);
    static PyObject* magnitude_squared(PyVectorObject*, PyObject*);
    static PyObject* normalize(PyVectorObject*, PyObject*);
    static PyObject* dot(PyVectorObject*, PyObject*);
    static PyObject* distance_to(PyVectorObject*, PyObject*);
    static PyObject* angle(PyVectorObject*, PyObject*);
    static PyObject* copy(PyVectorObject*, PyObject*);
    static PyObject* floor(PyVectorObject*, PyObject*);

    // Sequence protocol
    static Py_ssize_t sequence_length(PyObject*);
    static PyObject* sequence_item(PyObject*, Py_ssize_t);

    // Additional properties
    static PyObject* get_int(PyObject*, void*);
    
    static PyGetSetDef getsetters[];
    static PyMethodDef methods[];
};

namespace mcrfpydef {
    // Forward declare the PyNumberMethods and PySequenceMethods structures
    extern PyNumberMethods PyVector_as_number;
    extern PySequenceMethods PyVector_as_sequence;

    inline PyTypeObject PyVectorType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.Vector",
        .tp_basicsize = sizeof(PyVectorObject),
        .tp_itemsize = 0,
        .tp_repr = PyVector::repr,
        .tp_as_number = &PyVector_as_number,
        .tp_as_sequence = &PyVector_as_sequence,
        .tp_hash = PyVector::hash,
        .tp_flags = Py_TPFLAGS_DEFAULT,
        .tp_doc = PyDoc_STR(
            "Vector(), Vector(x: float, y: float), or Vector((x, y))\n\n"
            "2D vector for positions, sizes, and directions.\n\n"
            "Args:\n"
            "    x: X component.\n"
            "    y: Y component.\n\n"
            "Vector() is (0, 0). One number or None is not a vector (TypeError). A component is an\n"
            "int, float, or anything with __index__ or __float__ (numpy scalars, Fraction, Decimal).\n"
            "Vector is a math type: Vector(nan, 1) and Vector(inf, 0) are accepted; a nan or\n"
            "infinite component is rejected where it is STORED (a position, size, ... property).\n\n"
            "Supports arithmetic (+, -, *, /), abs(), len() == 2,\n"
            "indexing ([0] for x, [1] for y), hashing, and equality.\n\n"
            "Properties:\n"
            "    x (float): X component.\n"
            "    y (float): Y component.\n"
            "    int (tuple[int, int], read-only): Integer floor of (x, y).\n\n"
            "Note:\n"
            "    Vector is a VALUE TYPE (frozen 1.0 contract): properties that return a\n"
            "    Vector return a fresh COPY, so mutating a component of the returned object\n"
            "    is a silent no-op on the original. Use read-modify-writeback\n"
            "    (v = obj.pos; v.x = 5; obj.pos = v) or whole-value assignment\n"
            "    (obj.pos = mcrfpy.Vector(5, 0)).\n"
            "    See also: API stability policy (docs/api-stability.md)\n"
        ),
        .tp_richcompare = PyVector::richcompare,
        .tp_methods = PyVector::methods,
        .tp_getset = PyVector::getsetters,
        .tp_init = (initproc)PyVector::init,
        .tp_new = PyVector::pynew,
    };
}
