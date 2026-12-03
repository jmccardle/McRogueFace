// EntityCollection3D.h - Python collection type for Entity3D objects
// The entities of a Viewport3D, or the children of an Entity3D (#653)

#pragma once

#include "Common.h"
#include "Python.h"
#include "structmember.h"
#include <list>
#include <memory>

namespace mcrf {

// Forward declarations
class Entity3D;
class Viewport3D;

} // namespace mcrf

// Python object for EntityCollection3D
typedef struct {
    PyObject_HEAD
    std::shared_ptr<std::vector<std::shared_ptr<mcrf::Entity3D>>> data;
    // The owner: exactly one of these is set while the view is live (viewport.entities or
    // entity.children, #653); neither after release_view (#468).
    std::shared_ptr<mcrf::Viewport3D> viewport;
    std::shared_ptr<mcrf::Entity3D> parent;
    PyObject* weakreflist;  // #430: cacheable, so `vp.entities is vp.entities`
} PyEntityCollection3DObject;

// Python object for EntityCollection3D iterator
typedef struct {
    PyObject_HEAD
    std::shared_ptr<std::vector<std::shared_ptr<mcrf::Entity3D>>> data;
    // #560: an index, not a std::list iterator. A remove+append keeps the size (so the size guard
    // passes) but erases the node a stored iterator points at; an index is always re-resolved
    // against the live list and bounds-checked, as the 2D UIEntityCollection iterator does.
    Py_ssize_t index;
    int start_size;
} PyEntityCollection3DIterObject;

// EntityCollection3D - Python collection wrapper
class EntityCollection3D {
public:
    // #430: the one way to hand a viewport's entity collection to Python. The
    // collection has no C++ object of its own, so its cache key (`serial`) lives on
    // the owner: Viewport3D::entities_serial. Same object every call.
    static PyObject* pyobject_for(uint64_t& serial,
                                  const std::shared_ptr<std::vector<std::shared_ptr<mcrf::Entity3D>>>& data,
                                  const std::shared_ptr<mcrf::Viewport3D>& viewport);
    // #653: `entity.children`, cached on Entity3D::children_serial.
    static PyObject* pyobject_for_children(const std::shared_ptr<mcrf::Entity3D>& parent);

    // #468: exit teardown takes back the vector this view shares with its owner (and the
    // owner), leaving an empty view, so the owner alone holds its entities and the GC can see
    // cycles through them (Viewport3D / Entity3D traverseOwned).
    static void release_view(PyEntityCollection3DObject* self);

    // Python sequence + mapping protocol (the 2D EntityCollection's, #658)
    static PySequenceMethods sqmethods;
    static PyMappingMethods mpmethods;

    // Collection methods
    static PyObject* append(PyEntityCollection3DObject* self, PyObject* o);
    static PyObject* remove(PyEntityCollection3DObject* self, PyObject* o);
    static PyObject* clear(PyEntityCollection3DObject* self, PyObject* args);
    static PyObject* pop(PyEntityCollection3DObject* self, PyObject* args);
    static PyObject* extend(PyEntityCollection3DObject* self, PyObject* o);
    static PyObject* find(PyEntityCollection3DObject* self, PyObject* args, PyObject* kwds);
    static PyObject* insert(PyEntityCollection3DObject* self, PyObject* args);
    static PyObject* index_method(PyEntityCollection3DObject* self, PyObject* value);
    static PyObject* count(PyEntityCollection3DObject* self, PyObject* value);
    static PyMethodDef methods[];

    // Python type slots
    static PyObject* repr(PyEntityCollection3DObject* self);
    static int init(PyEntityCollection3DObject* self, PyObject* args, PyObject* kwds);
    static PyObject* iter(PyEntityCollection3DObject* self);

    // Sequence methods
    static Py_ssize_t len(PyEntityCollection3DObject* self);
    static PyObject* getitem(PyEntityCollection3DObject* self, Py_ssize_t index);
    static int setitem(PyEntityCollection3DObject* self, Py_ssize_t index, PyObject* value);
    static PyObject* concat(PyEntityCollection3DObject* self, PyObject* other);
    static PyObject* inplace_concat(PyEntityCollection3DObject* self, PyObject* other);
    static PyObject* subscript(PyEntityCollection3DObject* self, PyObject* key);
    static int ass_subscript(PyEntityCollection3DObject* self, PyObject* key, PyObject* value);
    static int contains(PyEntityCollection3DObject* self, PyObject* value);
};

// EntityCollection3DIter - Iterator
class EntityCollection3DIter {
public:
    static int init(PyEntityCollection3DIterObject* self, PyObject* args, PyObject* kwds);
    static PyObject* next(PyEntityCollection3DIterObject* self);
    static PyObject* repr(PyEntityCollection3DIterObject* self);
};

namespace mcrfpydef {

// Iterator type
inline PyTypeObject PyEntityCollection3DIterType = {
    .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "mcrfpy.EntityCollection3DIter",
    .tp_basicsize = sizeof(PyEntityCollection3DIterObject),
    .tp_itemsize = 0,
    .tp_dealloc = (destructor)[](PyObject* self)
    {
        PyEntityCollection3DIterObject* obj = (PyEntityCollection3DIterObject*)self;
        obj->data.reset();
        Py_TYPE(self)->tp_free(self);
    },
    .tp_repr = (reprfunc)EntityCollection3DIter::repr,
    .tp_flags = Py_TPFLAGS_DEFAULT,
    .tp_doc = PyDoc_STR("Iterator for EntityCollection3D"),
    .tp_iter = PyObject_SelfIter,
    .tp_iternext = (iternextfunc)EntityCollection3DIter::next,
    .tp_init = (initproc)EntityCollection3DIter::init,
    .tp_alloc = PyType_GenericAlloc,
    .tp_new = [](PyTypeObject* type, PyObject* args, PyObject* kwds) -> PyObject*
    {
        PyErr_SetString(PyExc_TypeError, "EntityCollection3DIter cannot be instantiated directly");
        return NULL;
    }
};

// Collection type
inline PyTypeObject PyEntityCollection3DType = {
    .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "mcrfpy.EntityCollection3D",
    .tp_basicsize = sizeof(PyEntityCollection3DObject),
    .tp_itemsize = 0,
    .tp_dealloc = (destructor)[](PyObject* self)
    {
        PyEntityCollection3DObject* obj = (PyEntityCollection3DObject*)self;
        if (obj->weakreflist) PyObject_ClearWeakRefs(self);
        // C++ members live in tp_alloc'd memory: destroy them explicitly.
        obj->data.~shared_ptr();
        obj->viewport.~shared_ptr();
        obj->parent.~shared_ptr();
        Py_TYPE(self)->tp_free(self);
    },
    .tp_repr = (reprfunc)EntityCollection3D::repr,
    .tp_as_sequence = &EntityCollection3D::sqmethods,
    .tp_as_mapping = &EntityCollection3D::mpmethods,
    .tp_flags = Py_TPFLAGS_DEFAULT,
    .tp_doc = PyDoc_STR("Collection of Entity3D objects: a Viewport3D's entities, or an Entity3D's children.\n\n"
                        "Supports the list operations of the 2D EntityCollection: indexing (negative indices count from the end),\n"
                        "slicing (get, assign, delete), len(), iteration, membership tests, +, +=, append, extend, insert,\n"
                        "remove, pop, clear, index, count and find.\n"
                        "An entity is in one such collection at most once: every add moves it here, out of its old\n"
                        "collection. Adding an entity to its own children, or to a descendant's, raises ValueError.\n\n"
                        "entities[key: int | slice] -> Entity3D | list[Entity3D]: IndexError when an index is out of range.\n\n"
                        "Example:\n"
                        "    viewport.entities.append(entity)\n"
                        "    for entity in viewport.entities:\n"
                        "        print(entity.pos)"),
    .tp_weaklistoffset = offsetof(PyEntityCollection3DObject, weakreflist),
    .tp_iter = (getiterfunc)EntityCollection3D::iter,
    .tp_methods = EntityCollection3D::methods,
    .tp_init = (initproc)EntityCollection3D::init,
    .tp_new = [](PyTypeObject* type, PyObject* args, PyObject* kwds) -> PyObject*
    {
        PyErr_SetString(PyExc_TypeError, "EntityCollection3D cannot be instantiated directly");
        return NULL;
    }
};

} // namespace mcrfpydef
