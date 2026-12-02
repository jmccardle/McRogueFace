// EntityCollection3D.cpp - Python collection for Entity3D objects

#include "EntityCollection3D.h"
#include <algorithm>
#include "Entity3D.h"
#include "Viewport3D.h"
#include "PyWrap.h"

// =============================================================================
// Sequence Methods
// =============================================================================

PySequenceMethods EntityCollection3D::sqmethods = {
    .sq_length = (lenfunc)EntityCollection3D::len,
    .sq_item = (ssizeargfunc)EntityCollection3D::getitem,
    .sq_contains = (objobjproc)EntityCollection3D::contains,
};

// =============================================================================
// EntityCollection3D Implementation
// =============================================================================

PyObject* EntityCollection3D::pyobject_for(uint64_t& serial,
    const std::shared_ptr<std::vector<std::shared_ptr<mcrf::Entity3D>>>& data,
    const std::shared_ptr<mcrf::Viewport3D>& viewport)
{
    return mcrf::cached_wrapper<PyEntityCollection3DObject>(serial,
        &mcrfpydef::PyEntityCollection3DType, [&](PyEntityCollection3DObject* o) {
            // tp_alloc zero-fills; construct the C++ members in place (dealloc destroys them).
            new (&o->data) std::shared_ptr<std::vector<std::shared_ptr<mcrf::Entity3D>>>(data);
            new (&o->viewport) std::shared_ptr<mcrf::Viewport3D>(viewport);
            new (&o->parent) std::shared_ptr<mcrf::Entity3D>();
            o->weakreflist = nullptr;
        });
}

PyObject* EntityCollection3D::pyobject_for_children(const std::shared_ptr<mcrf::Entity3D>& parent)
{
    return mcrf::cached_wrapper<PyEntityCollection3DObject>(parent->children_serial,
        &mcrfpydef::PyEntityCollection3DType, [&](PyEntityCollection3DObject* o) {
            new (&o->data) std::shared_ptr<std::vector<std::shared_ptr<mcrf::Entity3D>>>(parent->getChildren());
            new (&o->viewport) std::shared_ptr<mcrf::Viewport3D>();
            new (&o->parent) std::shared_ptr<mcrf::Entity3D>(parent);
            o->weakreflist = nullptr;
        });
}

void EntityCollection3D::release_view(PyEntityCollection3DObject* self)
{
    self->data = std::make_shared<std::vector<std::shared_ptr<mcrf::Entity3D>>>();
    self->viewport.reset();
    self->parent.reset();
}

namespace {
using EntityPtr = std::shared_ptr<mcrf::Entity3D>;

// The one owner of this view: a viewport (entities) or an entity (children, #653).
bool has_owner(PyEntityCollection3DObject* self)
{
    if (self->data && (self->viewport || self->parent)) return true;
    PyErr_SetString(PyExc_RuntimeError, "EntityCollection3D has no owner");
    return false;
}

// #442's rule for children: an entity can't become its own ancestor. Checked for every
// entity before any is moved.
bool check_adopt(PyEntityCollection3DObject* self, const EntityPtr& e)
{
    if (!self->parent || self->parent->canAdopt(e.get())) return true;
    PyErr_SetString(PyExc_ValueError,
                    "cannot add an Entity3D to its own children or to a descendant's: "
                    "it would be its own ancestor");
    return false;
}

// Move into this collection (#438/#447: out of wherever it was, never twice).
bool move_in(PyEntityCollection3DObject* self, const EntityPtr& e)
{
    if (self->parent) {
        if (!e->moveToParent(self->parent)) return check_adopt(self, e);  // sets the error
        return true;
    }
    e->moveToViewport(self->viewport);
    return true;
}

// Clear the back-reference of an entity already taken out of this collection's list.
void unlink(PyEntityCollection3DObject* self, const EntityPtr& e)
{
    if (self->parent) e->setParent(nullptr);
    else e->setViewport(nullptr);
}
} // namespace

PyObject* EntityCollection3D::repr(PyEntityCollection3DObject* self)
{
    if (!self->data) {
        return PyUnicode_FromString("<EntityCollection3D (null)>");
    }
    return PyUnicode_FromFormat("<EntityCollection3D with %zd entities>", self->data->size());
}

int EntityCollection3D::init(PyEntityCollection3DObject* self, PyObject* args, PyObject* kwds)
{
    PyErr_SetString(PyExc_TypeError, "EntityCollection3D cannot be instantiated directly");
    return -1;
}

PyObject* EntityCollection3D::iter(PyEntityCollection3DObject* self)
{
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Collection has no data");
        return NULL;
    }

    // Create iterator
    auto iter_type = &mcrfpydef::PyEntityCollection3DIterType;
    auto iter_obj = (PyEntityCollection3DIterObject*)iter_type->tp_alloc(iter_type, 0);
    if (!iter_obj) return NULL;

    // Initialize with placement new for iterator members
    new (&iter_obj->data) std::shared_ptr<std::vector<std::shared_ptr<mcrf::Entity3D>>>(self->data);
    iter_obj->index = 0;
    iter_obj->start_size = static_cast<int>(self->data->size());

    return (PyObject*)iter_obj;
}

Py_ssize_t EntityCollection3D::len(PyEntityCollection3DObject* self)
{
    if (!self->data) return 0;
    return static_cast<Py_ssize_t>(self->data->size());
}

PyObject* EntityCollection3D::getitem(PyEntityCollection3DObject* self, Py_ssize_t index)
{
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Collection has no data");
        return NULL;
    }

    // Handle negative indices
    Py_ssize_t size = static_cast<Py_ssize_t>(self->data->size());
    if (index < 0) index += size;
    if (index < 0 || index >= size) {
        PyErr_SetString(PyExc_IndexError, "EntityCollection3D index out of range");
        return NULL;
    }

    // O(1): the container is a vector (#329 pattern, #560)
    auto it = self->data->begin();
    std::advance(it, index);

    return mcrf::Entity3D::pyobject_for(*it);
}

int EntityCollection3D::contains(PyEntityCollection3DObject* self, PyObject* value)
{
    if (!self->data) return 0;

    // Check if value is an Entity3D
    if (!PyObject_TypeCheck(value, &mcrfpydef::PyEntity3DType)) {
        return 0;
    }

    auto entity_obj = (PyEntity3DObject*)value;
    if (!entity_obj->data) return 0;

    // Search for the entity
    for (const auto& e : *self->data) {
        if (e.get() == entity_obj->data.get()) {
            return 1;
        }
    }
    return 0;
}

PyObject* EntityCollection3D::append(PyEntityCollection3DObject* self, PyObject* o)
{
    if (!has_owner(self)) return NULL;

    // Check if argument is an Entity3D
    if (!PyObject_TypeCheck(o, &mcrfpydef::PyEntity3DType)) {
        PyErr_SetString(PyExc_TypeError, "Can only append Entity3D objects");
        return NULL;
    }

    auto entity_obj = (PyEntity3DObject*)o;
    if (!entity_obj->data) {
        PyErr_SetString(PyExc_ValueError, "Entity3D has no data");
        return NULL;
    }

    // #438/#447/#653: from another list, or to the end of this one -- never in two.
    EntityPtr entity = entity_obj->data;
    if (!check_adopt(self, entity) || !move_in(self, entity)) return NULL;

    Py_RETURN_NONE;
}

PyObject* EntityCollection3D::remove(PyEntityCollection3DObject* self, PyObject* o)
{
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Collection has no data");
        return NULL;
    }

    // Check if argument is an Entity3D
    if (!PyObject_TypeCheck(o, &mcrfpydef::PyEntity3DType)) {
        PyErr_SetString(PyExc_TypeError, "Can only remove Entity3D objects");
        return NULL;
    }

    auto entity_obj = (PyEntity3DObject*)o;
    if (!entity_obj->data) {
        PyErr_SetString(PyExc_ValueError, "Entity3D has no data");
        return NULL;
    }

    // Search and remove; then clear the back-reference (the caller's object keeps the
    // entity and its wrapper alive across the pin release)
    for (auto it = self->data->begin(); it != self->data->end(); ++it) {
        if (it->get() == entity_obj->data.get()) {
            EntityPtr entity = *it;
            self->data->erase(it);
            unlink(self, entity);
            Py_RETURN_NONE;
        }
    }

    PyErr_SetString(PyExc_ValueError, "Entity3D not in collection");
    return NULL;
}

PyObject* EntityCollection3D::clear(PyEntityCollection3DObject* self, PyObject* args)
{
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Collection has no data");
        return NULL;
    }

    // Detach the whole list first, then release each entity from the private copy:
    // setViewport(nullptr) drops the identity pin, which can run an entity subclass's __del__ (user
    // code) that mutates this collection; iterating the live list across that is a use-after-free.
    std::vector<std::shared_ptr<mcrf::Entity3D>> detached;
    detached.swap(*self->data);
    for (auto& entity : detached) {
        unlink(self, entity);
    }
    Py_RETURN_NONE;
}

PyObject* EntityCollection3D::pop(PyEntityCollection3DObject* self, PyObject* args, PyObject* kwds)
{
    static const char* kwlist[] = {"index", NULL};
    Py_ssize_t index = -1;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|n", const_cast<char**>(kwlist), &index)) {
        return NULL;
    }

    if (!self->data || self->data->empty()) {
        PyErr_SetString(PyExc_IndexError, "pop from empty EntityCollection3D");
        return NULL;
    }

    Py_ssize_t size = static_cast<Py_ssize_t>(self->data->size());
    if (index < 0) index += size;
    if (index < 0 || index >= size) {
        PyErr_SetString(PyExc_IndexError, "EntityCollection3D pop index out of range");
        return NULL;
    }

    // Iterate to the index
    auto it = self->data->begin();
    std::advance(it, index);

    auto entity = *it;

    // #430: take the wrapper BEFORE detaching. Detaching releases a subclass's identity
    // pin, which would otherwise let its wrapper die and come back as a base Entity3D.
    PyObject* result = mcrf::Entity3D::pyobject_for(entity);
    if (!result) return NULL;

    self->data->erase(it);
    unlink(self, entity);

    return result;
}

PyObject* EntityCollection3D::extend(PyEntityCollection3DObject* self, PyObject* o)
{
    if (!has_owner(self)) return NULL;

    PyObject* iterator = PyObject_GetIter(o);
    if (!iterator) {
        return NULL;
    }

    // First pass: validate all items are Entity3D
    std::vector<std::shared_ptr<mcrf::Entity3D>> to_add;
    PyObject* item;
    while ((item = PyIter_Next(iterator)) != NULL) {
        if (!PyObject_TypeCheck(item, &mcrfpydef::PyEntity3DType)) {
            Py_DECREF(item);
            Py_DECREF(iterator);
            PyErr_SetString(PyExc_TypeError, "extend() requires an iterable of Entity3D objects");
            return NULL;
        }
        auto entity_obj = (PyEntity3DObject*)item;
        if (!entity_obj->data) {
            Py_DECREF(item);
            Py_DECREF(iterator);
            PyErr_SetString(PyExc_ValueError, "Entity3D has no data");
            return NULL;
        }
        if (std::find(to_add.begin(), to_add.end(), entity_obj->data) != to_add.end()) {  // #447
            Py_DECREF(item);
            Py_DECREF(iterator);
            PyErr_SetString(PyExc_ValueError, "extend(): the same Entity3D appears twice");
            return NULL;
        }
        to_add.push_back(entity_obj->data);
        Py_DECREF(item);
    }
    Py_DECREF(iterator);

    if (PyErr_Occurred()) {
        return NULL;
    }

    // #653: no cycle anywhere, checked before anything moves. Moving the others can't
    // create one: none of them is an ancestor of the owner.
    for (auto& entity : to_add) {
        if (!check_adopt(self, entity)) return NULL;
    }
    // Second pass: move all validated entities (#438/#447)
    for (auto& entity : to_add) {
        if (!move_in(self, entity)) return NULL;
    }

    Py_RETURN_NONE;
}

PyObject* EntityCollection3D::find(PyEntityCollection3DObject* self, PyObject* args, PyObject* kwds)
{
    static const char* kwlist[] = {"name", NULL};
    const char* name = nullptr;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "s", const_cast<char**>(kwlist), &name)) {
        return NULL;
    }

    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Collection has no data");
        return NULL;
    }

    for (const auto& entity : *self->data) {
        if (entity->getName() == name) {
            return mcrf::Entity3D::pyobject_for(entity);
        }
    }

    Py_RETURN_NONE;
}

PyMethodDef EntityCollection3D::methods[] = {
    {"append", (PyCFunction)EntityCollection3D::append, METH_O,
     "append(entity: Entity3D, /) -> None\n\n"
     "Add an Entity3D to the collection."},
    {"remove", (PyCFunction)EntityCollection3D::remove, METH_O,
     "remove(entity: Entity3D, /) -> None\n\n"
     "Remove an Entity3D from the collection."},
    {"clear", (PyCFunction)EntityCollection3D::clear, METH_NOARGS,
     "clear() -> None\n\n"
     "Remove all entities from the collection."},
    {"pop", (PyCFunction)EntityCollection3D::pop, METH_VARARGS | METH_KEYWORDS,
     "pop(index: int = -1) -> Entity3D\n\n"
     "Remove and return Entity3D at index (default: last)."},
    {"extend", (PyCFunction)EntityCollection3D::extend, METH_O,
     "extend(iterable: Iterable[Entity3D], /) -> None\n\n"
     "Add all Entity3D objects from iterable to the collection."},
    {"find", (PyCFunction)EntityCollection3D::find, METH_VARARGS | METH_KEYWORDS,
     "find(name: str) -> Entity3D | None\n\n"
     "Find an Entity3D by name. Returns None if not found."},
    {NULL}  // Sentinel
};

// =============================================================================
// EntityCollection3DIter Implementation
// =============================================================================

int EntityCollection3DIter::init(PyEntityCollection3DIterObject* self, PyObject* args, PyObject* kwds)
{
    PyErr_SetString(PyExc_TypeError, "EntityCollection3DIter cannot be instantiated directly");
    return -1;
}

PyObject* EntityCollection3DIter::next(PyEntityCollection3DIterObject* self)
{
    if (!self->data) {
        PyErr_SetNone(PyExc_StopIteration);
        return NULL;
    }

    // Check for modification during iteration
    if (static_cast<int>(self->data->size()) != self->start_size) {
        PyErr_SetString(PyExc_RuntimeError, "Collection modified during iteration");
        return NULL;
    }

    // Check if we've reached the end
    if (self->index >= static_cast<Py_ssize_t>(self->data->size())) {
        PyErr_SetNone(PyExc_StopIteration);
        return NULL;
    }

    // Get current entity and advance
    auto it = self->data->begin();
    std::advance(it, self->index);
    auto entity = *it;
    ++self->index;

    return mcrf::Entity3D::pyobject_for(entity);
}

PyObject* EntityCollection3DIter::repr(PyEntityCollection3DIterObject* self)
{
    return PyUnicode_FromString("<EntityCollection3DIter>");
}
