// EntityCollection3D.cpp - Python collection for Entity3D objects

#include "EntityCollection3D.h"
#include <algorithm>
#include "Entity3D.h"
#include "Viewport3D.h"
#include "PyWrap.h"

// =============================================================================
// Sequence + mapping protocol: the 2D EntityCollection's (#658). Same exception types and
// messages (with the type names of this collection); every add MOVES (#438/#447/#653).
// =============================================================================

PySequenceMethods EntityCollection3D::sqmethods = {
    .sq_length = (lenfunc)EntityCollection3D::len,
    .sq_concat = (binaryfunc)EntityCollection3D::concat,
    .sq_repeat = NULL,
    .sq_item = (ssizeargfunc)EntityCollection3D::getitem,
    .was_sq_slice = NULL,
    .sq_ass_item = (ssizeobjargproc)EntityCollection3D::setitem,
    .was_sq_ass_slice = NULL,
    .sq_contains = (objobjproc)EntityCollection3D::contains,
    .sq_inplace_concat = (binaryfunc)EntityCollection3D::inplace_concat,
    .sq_inplace_repeat = NULL,
};

PyMappingMethods EntityCollection3D::mpmethods = {
    .mp_length = (lenfunc)EntityCollection3D::len,
    .mp_subscript = (binaryfunc)EntityCollection3D::subscript,
    .mp_ass_subscript = (objobjargproc)EntityCollection3D::ass_subscript,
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
using EntityVec = std::vector<EntityPtr>;

// The list behind the view, or nullptr with RuntimeError set.
EntityVec* vec_of(PyEntityCollection3DObject* self)
{
    if (!self->data) PyErr_SetString(PyExc_RuntimeError, "EntityCollection3D data is null");
    return self->data.get();
}

// The one owner of this view: a viewport (entities) or an entity (children, #653).
bool has_owner(PyEntityCollection3DObject* self)
{
    if (self->data && (self->viewport || self->parent)) return true;
    PyErr_SetString(PyExc_RuntimeError, "EntityCollection3D has no owner");
    return false;
}

// #447: the entity behind an argument, or nullptr with TypeError / RuntimeError set.
EntityPtr entity_arg(PyObject* o, const char* what)
{
    if (!PyObject_TypeCheck(o, &mcrfpydef::PyEntity3DType)) {
        PyErr_Format(PyExc_TypeError, "%s requires Entity3D objects, not %.200s", what, Py_TYPE(o)->tp_name);
        return nullptr;
    }
    auto entity = ((PyEntity3DObject*)o)->data;
    if (!entity) PyErr_SetString(PyExc_RuntimeError, "Invalid Entity3D object");
    return entity;
}

// #447: every item of `o`, validated before anything moves: Entity3Ds only, each at most
// once (one entity can't fill two slots).
bool entity_items(PyObject* o, const char* what, EntityVec& out)
{
    PyObject* iterator = PyObject_GetIter(o);
    if (!iterator) {
        PyErr_Format(PyExc_TypeError, "%s requires an iterable", what);
        return false;
    }
    PyObject* item;
    while ((item = PyIter_Next(iterator)) != NULL) {
        auto entity = entity_arg(item, what);
        Py_DECREF(item);
        if (!entity) { Py_DECREF(iterator); return false; }
        if (std::find(out.begin(), out.end(), entity) != out.end()) {
            Py_DECREF(iterator);
            PyErr_Format(PyExc_ValueError, "%s: the same Entity3D appears twice", what);
            return false;
        }
        out.push_back(entity);
    }
    Py_DECREF(iterator);
    return !PyErr_Occurred();
}

bool member(const EntityVec& v, const EntityPtr& e)
{
    return std::find(v.begin(), v.end(), e) != v.end();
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

// Move into this collection, at the end (#438/#447: out of wherever it was, never twice).
bool move_in(PyEntityCollection3DObject* self, const EntityPtr& e)
{
    if (self->parent) {
        if (!e->moveToParent(self->parent)) return check_adopt(self, e);  // sets the error
        return true;
    }
    e->moveToViewport(self->viewport);
    return true;
}

// Set the back-reference of an entity already placed in this collection's list (syncs the
// identity pin, #436). The list edit comes first, the pin last.
// Callers have run check_adopt on `e` before mutating anything, so the canAdopt test here is
// an invariant: false (ValueError set) only if a caller forgot.
bool attach(PyEntityCollection3DObject* self, const EntityPtr& e)
{
    if (self->parent) {
        if (!self->parent->canAdopt(e.get())) return check_adopt(self, e);
        e->setParent(self->parent);
    } else {
        e->setViewport(self->viewport);
    }
    return true;
}

// Clear the back-reference of an entity already taken out of this collection's list.
void unlink(PyEntityCollection3DObject* self, const EntityPtr& e)
{
    if (self->parent) e->setParent(nullptr);
    else e->setViewport(nullptr);
}

// Resolve a possibly negative index against `size`; false (IndexError with `msg`) if out of range.
bool resolve_index(Py_ssize_t& index, Py_ssize_t size, const char* msg)
{
    if (index < 0) index += size;
    if (index < 0 || index >= size) {
        PyErr_SetString(PyExc_IndexError, msg);
        return false;
    }
    return true;
}

// Name matching with wildcards, as in the 2D EntityCollection.find.
bool match_name(const std::string& name, const std::string& pattern)
{
    if (pattern.find('*') == std::string::npos) return name == pattern;
    if (pattern == "*") return true;
    if (pattern.front() == '*' && pattern.back() == '*' && pattern.length() > 2) {
        return name.find(pattern.substr(1, pattern.length() - 2)) != std::string::npos;
    }
    if (pattern.front() == '*') {
        std::string suffix = pattern.substr(1);
        return name.length() >= suffix.length() &&
               name.compare(name.length() - suffix.length(), suffix.length(), suffix) == 0;
    }
    if (pattern.back() == '*') {
        std::string prefix = pattern.substr(0, pattern.length() - 1);
        return name.compare(0, prefix.length(), prefix) == 0;
    }
    return name == pattern;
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
    if (!vec_of(self)) return NULL;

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
    return self->data ? static_cast<Py_ssize_t>(self->data->size()) : 0;
}

PyObject* EntityCollection3D::getitem(PyEntityCollection3DObject* self, Py_ssize_t index)
{
    auto vec = vec_of(self);
    if (!vec) return NULL;
    if (!resolve_index(index, static_cast<Py_ssize_t>(vec->size()), "EntityCollection3D index out of range"))
        return NULL;
    return mcrf::Entity3D::pyobject_for((*vec)[index]);
}

int EntityCollection3D::setitem(PyEntityCollection3DObject* self, Py_ssize_t index, PyObject* value)
{
    auto vec = vec_of(self);
    if (!vec) return -1;
    if (!resolve_index(index, static_cast<Py_ssize_t>(vec->size()),
                       "EntityCollection3D assignment index out of range"))
        return -1;

    // Deletion: erase FIRST (holding the entity); releasing the pin can run a subclass's
    // __del__ (user code) that mutates this list (#558)
    if (value == NULL) {
        EntityPtr victim = (*vec)[index];
        vec->erase(vec->begin() + index);
        unlink(self, victim);
        return 0;
    }

    auto entity = entity_arg(value, "EntityCollection3D assignment");
    if (!entity || !has_owner(self) || !check_adopt(self, entity)) return -1;

    // #447: replace the entity that is at `index` NOW, wherever it ends up after the
    // incoming one leaves its old slot (which may be in this list, before it).
    EntityPtr old = (*vec)[index];
    if (old == entity) return 0;
    const bool was_member = member(*vec, entity);
    entity->removeFromViewport();
    auto pos = std::find(vec->begin(), vec->end(), old);
    *pos = entity;
    if (!was_member && !attach(self, entity)) return -1;
    unlink(self, old);  // last: may release the old entity's wrapper (#436)
    return 0;
}

int EntityCollection3D::contains(PyEntityCollection3DObject* self, PyObject* value)
{
    auto vec = vec_of(self);
    if (!vec) return -1;
    if (!PyObject_TypeCheck(value, &mcrfpydef::PyEntity3DType)) return 0;  // can't be in it
    auto entity = ((PyEntity3DObject*)value)->data;
    if (!entity) return 0;
    return member(*vec, entity) ? 1 : 0;
}

PyObject* EntityCollection3D::concat(PyEntityCollection3DObject* self, PyObject* other)
{
    if (!PySequence_Check(other)) {
        PyErr_SetString(PyExc_TypeError, "can only concatenate sequence to EntityCollection3D");
        return NULL;
    }
    if (!vec_of(self)) return NULL;

    // #558: __len__ is user code that can change this collection: read our size AFTER it
    Py_ssize_t other_len = PySequence_Length(other);
    if (other_len == -1) return NULL;
    Py_ssize_t self_len = static_cast<Py_ssize_t>(self->data->size());

    PyObject* result_list = PyList_New(self_len + other_len);
    if (!result_list) return NULL;

    Py_ssize_t idx = 0;
    for (const auto& entity : *self->data) {
        PyObject* obj = mcrf::Entity3D::pyobject_for(entity);
        if (!obj) { Py_DECREF(result_list); return NULL; }
        PyList_SET_ITEM(result_list, idx++, obj);
    }
    for (Py_ssize_t i = 0; i < other_len; i++) {
        PyObject* item = PySequence_GetItem(other, i);
        if (!item) { Py_DECREF(result_list); return NULL; }
        PyList_SET_ITEM(result_list, self_len + i, item);
    }
    return result_list;
}

PyObject* EntityCollection3D::inplace_concat(PyEntityCollection3DObject* self, PyObject* other)
{
    PyObject* result = extend(self, other);
    if (!result) return NULL;
    Py_DECREF(result);
    Py_INCREF(self);
    return (PyObject*)self;
}

PyObject* EntityCollection3D::subscript(PyEntityCollection3DObject* self, PyObject* key)
{
    if (PyLong_Check(key)) {
        Py_ssize_t index = PyLong_AsSsize_t(key);
        if (index == -1 && PyErr_Occurred()) return NULL;
        return getitem(self, index);
    }
    if (PySlice_Check(key)) {
        Py_ssize_t start, stop, step;
        // #558: unpack (the slice's __index__ is user code) BEFORE reading the collection size
        if (PySlice_Unpack(key, &start, &stop, &step) < 0) return NULL;
        auto vec = vec_of(self);
        if (!vec) return NULL;
        Py_ssize_t slicelength = PySlice_AdjustIndices(vec->size(), &start, &stop, step);

        PyObject* result_list = PyList_New(slicelength);
        if (!result_list) return NULL;
        for (Py_ssize_t i = 0, cur = start; i < slicelength; i++, cur += step) {
            PyObject* obj = mcrf::Entity3D::pyobject_for((*vec)[cur]);
            if (!obj) { Py_DECREF(result_list); return NULL; }
            PyList_SET_ITEM(result_list, i, obj);
        }
        return result_list;
    }
    PyErr_Format(PyExc_TypeError, "EntityCollection3D indices must be integers or slices, not %.200s",
                 Py_TYPE(key)->tp_name);
    return NULL;
}

int EntityCollection3D::ass_subscript(PyEntityCollection3DObject* self, PyObject* key, PyObject* value)
{
    if (PyLong_Check(key)) {
        Py_ssize_t index = PyLong_AsSsize_t(key);
        if (index == -1 && PyErr_Occurred()) return -1;
        return setitem(self, index, value);
    }
    if (!PySlice_Check(key)) {
        PyErr_Format(PyExc_TypeError, "EntityCollection3D indices must be integers or slices, not %.200s",
                     Py_TYPE(key)->tp_name);
        return -1;
    }

    Py_ssize_t start, stop, step, slicelength;
    // #558: unpack (the slice's __index__ is user code) BEFORE reading the collection size
    if (PySlice_Unpack(key, &start, &stop, &step) < 0) return -1;
    auto vec = vec_of(self);
    if (!vec) return -1;

    // Deletion: erase FIRST (holding the removed entities), release the pins afterwards (#558)
    if (value == NULL) {
        slicelength = PySlice_AdjustIndices(vec->size(), &start, &stop, step);
        std::vector<Py_ssize_t> indices;
        for (Py_ssize_t i = 0, cur = start; i < slicelength; i++, cur += step) indices.push_back(cur);
        std::sort(indices.rbegin(), indices.rend());  // back to front keeps the rest valid
        EntityVec removed;
        for (Py_ssize_t idx : indices) {
            removed.push_back((*vec)[idx]);
            vec->erase(vec->begin() + idx);
        }
        for (auto& e : removed) unlink(self, e);  // last: may run user code (#436)
        return 0;
    }

    // Assignment
    if (!PySequence_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "can only assign sequence to slice");
        return -1;
    }
    if (!has_owner(self)) return -1;
    EntityVec new_items;
    if (!entity_items(value, "EntityCollection3D slice assignment", new_items)) return -1;
    Py_ssize_t value_len = static_cast<Py_ssize_t>(new_items.size());
    // #558: the collection size only now, after every conversion above
    slicelength = PySlice_AdjustIndices(vec->size(), &start, &stop, step);
    if (step != 1 && slicelength != value_len) {
        PyErr_Format(PyExc_ValueError,
                     "attempt to assign sequence of size %zd to extended slice of size %zd",
                     value_len, slicelength);
        return -1;
    }
    // #653: no cycle, checked before anything moves
    for (auto& e : new_items)
        if (!check_adopt(self, e)) return -1;

    // #447: build the final list, then commit it. An incoming entity that is already a
    // member elsewhere in this list MOVES into the slice: its old slot is dropped, never
    // duplicated. `previous` keeps every entity alive until the pins below are settled.
    const EntityVec previous = *vec;
    auto incoming = [&](const EntityPtr& e) { return member(new_items, e); };
    EntityVec result;
    if (step == 1) {
        Py_ssize_t end = std::max(start, stop);
        for (Py_ssize_t k = 0; k < start; k++)
            if (!incoming(previous[k])) result.push_back(previous[k]);
        result.insert(result.end(), new_items.begin(), new_items.end());
        for (Py_ssize_t k = end; k < static_cast<Py_ssize_t>(previous.size()); k++)
            if (!incoming(previous[k])) result.push_back(previous[k]);
    } else {
        EntityVec slots = previous;
        std::vector<bool> assigned(slots.size(), false);
        for (Py_ssize_t i = 0, cur = start; i < slicelength; i++, cur += step) {
            slots[cur] = new_items[i];
            assigned[cur] = true;
        }
        for (size_t k = 0; k < slots.size(); k++)
            if (assigned[k] || !incoming(slots[k])) result.push_back(slots[k]);
    }

    // Entities from other collections leave them first (their lists).
    for (auto& e : new_items)
        if (!member(previous, e)) e->removeFromViewport();
    *vec = result;
    for (auto& e : new_items)
        if (!member(previous, e) && !attach(self, e)) return -1;
    // Last: releasing a displaced entity's pin may free its wrapper (#436).
    for (auto& e : previous)
        if (!member(result, e)) unlink(self, e);
    return 0;
}

PyObject* EntityCollection3D::append(PyEntityCollection3DObject* self, PyObject* o)
{
    auto entity = entity_arg(o, "EntityCollection3D.append");
    if (!entity || !has_owner(self)) return NULL;

    // #438/#447/#653: from another list, or to the end of this one -- never in two.
    if (!check_adopt(self, entity) || !move_in(self, entity)) return NULL;
    Py_RETURN_NONE;
}

PyObject* EntityCollection3D::insert(PyEntityCollection3DObject* self, PyObject* args)
{
    Py_ssize_t index;
    PyObject* o;
    if (!PyArg_ParseTuple(args, "nO", &index, &o)) return NULL;
    auto entity = entity_arg(o, "EntityCollection3D.insert");
    if (!entity || !has_owner(self)) return NULL;
    if (!check_adopt(self, entity) || !move_in(self, entity)) return NULL;

    // list.insert() index semantics, resolved after the entity left its old slot (so
    // inserting a member moves it): the move put it last; rotate it to `index`.
    auto& vec = *self->data;
    Py_ssize_t others = static_cast<Py_ssize_t>(vec.size()) - 1;
    if (index < 0) index = std::max<Py_ssize_t>(index + others, 0);
    if (index > others) index = others;
    std::rotate(vec.begin() + index, vec.end() - 1, vec.end());
    Py_RETURN_NONE;
}

PyObject* EntityCollection3D::remove(PyEntityCollection3DObject* self, PyObject* o)
{
    if (!PyObject_TypeCheck(o, &mcrfpydef::PyEntity3DType)) {
        PyErr_SetString(PyExc_TypeError, "EntityCollection3D.remove requires an Entity3D object");
        return NULL;
    }
    auto entity = ((PyEntity3DObject*)o)->data;
    if (!entity) {
        PyErr_SetString(PyExc_RuntimeError, "Invalid Entity3D object");
        return NULL;
    }
    auto vec = vec_of(self);
    if (!vec) return NULL;

    // Erase, then clear the back-reference (the caller's object keeps the entity and its
    // wrapper alive across the pin release)
    auto it = std::find(vec->begin(), vec->end(), entity);
    if (it == vec->end()) {
        PyErr_SetString(PyExc_ValueError, "Entity3D not in EntityCollection3D");
        return NULL;
    }
    vec->erase(it);
    unlink(self, entity);
    Py_RETURN_NONE;
}

PyObject* EntityCollection3D::clear(PyEntityCollection3DObject* self, PyObject* args)
{
    auto vec = vec_of(self);
    if (!vec) return NULL;

    // Detach the whole list first, then release each entity from the private copy:
    // unlink drops the identity pin, which can run an entity subclass's __del__ (user
    // code) that mutates this collection; iterating the live list across that is a use-after-free.
    EntityVec detached;
    detached.swap(*vec);
    for (auto& entity : detached) unlink(self, entity);
    Py_RETURN_NONE;
}

PyObject* EntityCollection3D::pop(PyEntityCollection3DObject* self, PyObject* args)
{
    Py_ssize_t index = -1;
    if (!PyArg_ParseTuple(args, "|n", &index)) return NULL;

    auto vec = vec_of(self);
    if (!vec) return NULL;
    if (vec->empty()) {
        PyErr_SetString(PyExc_IndexError, "pop from empty EntityCollection3D");
        return NULL;
    }
    if (!resolve_index(index, static_cast<Py_ssize_t>(vec->size()), "pop index out of range")) return NULL;

    EntityPtr entity = (*vec)[index];

    // #430: take the wrapper BEFORE detaching. Detaching releases a subclass's identity
    // pin, which would otherwise let its wrapper die and come back as a base Entity3D.
    PyObject* result = mcrf::Entity3D::pyobject_for(entity);
    if (!result) return NULL;

    vec->erase(vec->begin() + index);
    unlink(self, entity);
    return result;
}

PyObject* EntityCollection3D::extend(PyEntityCollection3DObject* self, PyObject* o)
{
    if (!has_owner(self)) return NULL;
    // Validate ALL items before moving any.
    EntityVec items;
    if (!entity_items(o, "EntityCollection3D.extend", items)) return NULL;
    // #653: no cycle anywhere, checked before anything moves. Moving the others can't
    // create one: none of them is an ancestor of the owner.
    for (auto& entity : items)
        if (!check_adopt(self, entity)) return NULL;
    for (auto& entity : items)
        if (!move_in(self, entity)) return NULL;  // #438/#447
    Py_RETURN_NONE;
}

PyObject* EntityCollection3D::index_method(PyEntityCollection3DObject* self, PyObject* value)
{
    auto vec = vec_of(self);
    if (!vec) return NULL;
    if (!PyObject_TypeCheck(value, &mcrfpydef::PyEntity3DType)) {
        PyErr_SetString(PyExc_TypeError, "EntityCollection3D.index requires an Entity3D object");
        return NULL;
    }
    auto entity = ((PyEntity3DObject*)value)->data;
    if (!entity) {
        PyErr_SetString(PyExc_RuntimeError, "Invalid Entity3D object");
        return NULL;
    }
    auto it = std::find(vec->begin(), vec->end(), entity);
    if (it == vec->end()) {
        PyErr_SetString(PyExc_ValueError, "Entity3D not in EntityCollection3D");
        return NULL;
    }
    return PyLong_FromSsize_t(it - vec->begin());
}

PyObject* EntityCollection3D::count(PyEntityCollection3DObject* self, PyObject* value)
{
    auto vec = vec_of(self);
    if (!vec) return NULL;
    if (!PyObject_TypeCheck(value, &mcrfpydef::PyEntity3DType)) return PyLong_FromLong(0);
    auto entity = ((PyEntity3DObject*)value)->data;
    if (!entity) return PyLong_FromLong(0);
    return PyLong_FromSsize_t(std::count(vec->begin(), vec->end(), entity));
}

PyObject* EntityCollection3D::find(PyEntityCollection3DObject* self, PyObject* args, PyObject* kwds)
{
    static const char* kwlist[] = {"name", NULL};
    const char* name = nullptr;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "s", const_cast<char**>(kwlist), &name)) return NULL;

    auto vec = vec_of(self);
    if (!vec) return NULL;

    std::string pattern(name);
    if (pattern.find('*') != std::string::npos) {
        PyObject* results = PyList_New(0);
        if (!results) return NULL;
        for (const auto& entity : *vec) {
            if (!match_name(entity->getName(), pattern)) continue;
            mcrf::PyRef py_entity(mcrf::Entity3D::pyobject_for(entity));
            if (!py_entity || PyList_Append(results, py_entity.get()) < 0) {
                Py_DECREF(results);
                return NULL;
            }
        }
        return results;
    }
    for (const auto& entity : *vec) {
        if (entity->getName() == pattern) return mcrf::Entity3D::pyobject_for(entity);
    }
    Py_RETURN_NONE;
}

PyMethodDef EntityCollection3D::methods[] = {
    {"append", (PyCFunction)EntityCollection3D::append, METH_O,
     "append(entity: Entity3D) -> None\n\n"
     "Add an entity to the end of the collection, moving it out of any collection it is in.\n"
     "Raises ValueError if it would be its own ancestor (children)."},
    {"extend", (PyCFunction)EntityCollection3D::extend, METH_O,
     "extend(iterable: Iterable[Entity3D]) -> None\n\n"
     "Add all entities from an iterable, validated first, each moved here. Raises TypeError for\n"
     "a non-Entity3D item, ValueError for a duplicate or an ancestor (children)."},
    {"insert", (PyCFunction)EntityCollection3D::insert, METH_VARARGS,
     "insert(index: int, entity: Entity3D) -> None\n\n"
     "Insert entity at index. Like list.insert(), indices past the end append; a member moves."},
    {"remove", (PyCFunction)EntityCollection3D::remove, METH_O,
     "remove(entity: Entity3D) -> None\n\n"
     "Remove first occurrence of entity from the collection. Raises ValueError if absent."},
    {"pop", (PyCFunction)EntityCollection3D::pop, METH_VARARGS,
     "pop(index: int = -1) -> Entity3D\n\n"
     "Remove and return entity at index (default: last). Raises IndexError if empty or out of range."},
    {"clear", (PyCFunction)EntityCollection3D::clear, METH_NOARGS,
     "clear() -> None\n\n"
     "Remove every entity, detaching each as remove() does."},
    {"index", (PyCFunction)EntityCollection3D::index_method, METH_O,
     "index(entity: Entity3D) -> int\n\n"
     "Return index of first occurrence of entity. Raises ValueError if absent."},
    {"count", (PyCFunction)EntityCollection3D::count, METH_O,
     "count(entity: Entity3D) -> int\n\n"
     "Count occurrences of entity in the collection."},
    {"find", (PyCFunction)EntityCollection3D::find, METH_VARARGS | METH_KEYWORDS,
     "find(name: str) -> Entity3D | list[Entity3D] | None\n\n"
     "Find entities by name. Returns a single entity for an exact match (None if absent), or a\n"
     "list for wildcard patterns: 'prefix*', '*suffix', '*substring*'."},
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

    // Same guard and message as the 2D iterator
    if (static_cast<int>(self->data->size()) != self->start_size) {
        PyErr_SetString(PyExc_RuntimeError, "EntityCollection3D changed size during iteration");
        return NULL;
    }

    // Bounds-checked against the live size, so a shrink can never read past the vector
    if (self->index >= static_cast<Py_ssize_t>(self->data->size())) {
        PyErr_SetNone(PyExc_StopIteration);
        return NULL;
    }

    auto entity = (*self->data)[self->index];
    ++self->index;

    return mcrf::Entity3D::pyobject_for(entity);
}

PyObject* EntityCollection3DIter::repr(PyEntityCollection3DIterObject* self)
{
    return PyUnicode_FromString("<EntityCollection3DIter>");
}
