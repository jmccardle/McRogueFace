#include "UICollection.h"
#include "Scene.h"
#include "PyWrap.h"
#include "McRFPy_Doc.h"

#include "UIFrame.h"
#include "UICaption.h"
#include "UISprite.h"
#include "PyGridData.h"
#include "UIGridView.h"
#include "UILine.h"
#include "UICircle.h"
#include "UIParticleEmitter.h"
#include "UIArc.h"
#include "widgets/UITextArea.h"
#include "widgets/UIButton.h"
#include "widgets/UIPanel.h"
#include "widgets/UITreeView.h"
#include "3d/Viewport3D.h"
#include "McRFPy_API.h"
#include "PythonObjectCache.h"
#include <climits>
#include <algorithm>

using namespace mcrfpydef;

// #369: promoted to UIDrawable::pyobject_for so .parent, find(), and collection
// indexing all hand back the same wrapper for the same C++ object.
static PyObject* convertDrawableToPython(std::shared_ptr<UIDrawable> drawable) {
    return UIDrawable::pyobject_for(drawable);
}

// #377: the parent link is the inverse of collection membership, so EVERY mutator
// has to maintain it -- not just append(), which was the only one that did. These
// two helpers are the single place that knows how: a scene collection parents via
// setParentScene() (it has no owner drawable, so owner.lock() is null and
// setParent() would silently unparent the child), a drawable-owned one via
// setParent().
//
// #373: they are also the pin points. setParent()/setParentScene() re-evaluate the
// strong ref that keeps a Python subclass wrapper alive while its C++ object is in
// a collection, so linking and unlinking here is what makes the pin correct.
static void link_child(PyUICollectionObject* self, std::shared_ptr<UIDrawable> drawable) {
    if (!self->scene.expired()) {
        drawable->setParentScene(self->scene);
    } else {
        drawable->setParent(self->owner.lock());
    }
}

// The ChildZ (highest z_index) of the owner of this collection: its scene, or its Frame / Grid.
static ChildZ* collection_z(PyUICollectionObject* self) {
    if (auto scene = self->scene.lock()) return &scene->ui_elements_z;
    auto owner = self->owner.lock();
    if (!owner) return nullptr;
    if (isFrameKind(owner->derived_type())) return &std::static_pointer_cast<UIFrame>(owner)->children_z;
    if (owner->derived_type() == PyObjectsEnum::UIGRIDVIEW) return &std::static_pointer_cast<UIGridView>(owner)->children_z;
    return nullptr;
}

// Assign a z_index to a drawable that may already be a member of some collection, telling that
// collection's ChildZ.
static void set_z(const std::shared_ptr<UIDrawable>& d, int z) {
    const int old_z = d->z_index;
    d->z_index = z;
    d->noteZChanged(old_z);
}

// #442: call before mutating anything; see UIDrawable::canAdopt.
static bool can_link(PyUICollectionObject* self, const std::shared_ptr<UIDrawable>& drawable) {
    return UIDrawable::canAdopt(self->owner.lock(), drawable.get());
}

// Call BEFORE erasing from the vector: setParent(nullptr) may drop the last strong
// ref to the wrapper, whose dealloc releases its shared_ptr to the drawable. While
// the vector still holds the element, `drawable` cannot be freed under us.
static void unlink_child(std::shared_ptr<UIDrawable> drawable) {
    drawable->setParent(nullptr);
}

// Helper to extract shared_ptr<UIDrawable> from any UIDrawable Python subclass.
// Returns nullptr without setting an error if the type doesn't match.
static std::shared_ptr<UIDrawable> extractDrawable(PyObject* o) {
    if (PyObject_TypeCheck(o, &PyUIFrameType))
        return ((PyUIFrameObject*)o)->data;
    if (PyObject_TypeCheck(o, &PyUICaptionType))
        return ((PyUICaptionObject*)o)->data;
    if (PyObject_TypeCheck(o, &PyUISpriteType))
        return ((PyUISpriteObject*)o)->data;
    // #361: a GridData is NOT a drawable and cannot be appended to a collection.
    // It falls through to the caller's TypeError -- appending a map to a scene used
    // to draw the whole grid a second time through a frozen, invisible camera.
    if (PyObject_TypeCheck(o, &PyUIGridViewType))
        return ((PyUIGridViewObject*)o)->data;
    if (PyObject_TypeCheck(o, &PyUILineType))
        return ((PyUILineObject*)o)->data;
    if (PyObject_TypeCheck(o, &PyUICircleType))
        return ((PyUICircleObject*)o)->data;
    if (PyObject_TypeCheck(o, &PyUIArcType))
        return ((PyUIArcObject*)o)->data;
    if (PyObject_TypeCheck(o, &PyUIParticleEmitterType))
        return ((PyUIParticleEmitterObject*)o)->data;
    if (PyObject_TypeCheck(o, &PyViewport3DType))
        return ((PyViewport3DObject*)o)->data;
    if (PyObject_TypeCheck(o, &PyUITextAreaType) || PyObject_TypeCheck(o, &PyUITextInputType))
        return ((PyUITextAreaObject*)o)->data;
    if (PyObject_TypeCheck(o, &PyUIButtonType))
        return ((PyUIButtonObject*)o)->data;
    if (PyObject_TypeCheck(o, &PyUIPanelType))
        return ((PyUIPanelObject*)o)->data;
    if (PyObject_TypeCheck(o, &PyUITreeViewType))
        return ((PyUITreeViewObject*)o)->data;
    return nullptr;
}

std::shared_ptr<UIDrawable> UICollection::drawable_from(PyObject* o) {
    return extractDrawable(o);
}

int UICollectionIter::init(PyUICollectionIterObject* self, PyObject* args, PyObject* kwds)
{
    PyErr_SetString(PyExc_TypeError, "UICollection cannot be instantiated: a C++ data source is required.");
    return -1;
}

PyObject* UICollectionIter::next(PyUICollectionIterObject* self)
{
    // Check if self and self->data are valid
    if (!self || !self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Iterator object or data is null");
        return NULL;
    }
    
    if (self->data->size() != self->start_size)
    {
        PyErr_SetString(PyExc_RuntimeError, "collection changed size during iteration");
        return NULL;
    }

    if (self->index > self->start_size - 1)
    {
        PyErr_SetNone(PyExc_StopIteration);
        return NULL;
    }
	self->index++;
    auto vec = self->data.get();
    if (!vec)
    {
        PyErr_SetString(PyExc_RuntimeError, "the collection store returned a null pointer");
        return NULL;
    }
    auto target = (*vec)[self->index-1];
    // Return the proper Python object for this UIDrawable
    return convertDrawableToPython(target);
}

PyObject* UICollectionIter::repr(PyUICollectionIterObject* self)
{
	std::ostringstream ss;
	if (!self->data) ss << "<UICollectionIter (invalid internal object)>";
	else {
	    ss << "<UICollectionIter (" << self->data->size() << " child objects, @ index " << self->index  << ")>";
	}
	std::string repr_str = ss.str();
	return PyUnicode_DecodeUTF8(repr_str.c_str(), repr_str.size(), "replace");
}

PyObject* UICollection::pyobject_for(uint64_t& serial,
                                     const std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>>& data,
                                     const std::shared_ptr<UIDrawable>& owner,
                                     const std::weak_ptr<Scene>& scene)
{
    return mcrf::cached_wrapper<PyUICollectionObject>(serial, &mcrfpydef::PyUICollectionType,
        [&](PyUICollectionObject* o) {
            // tp_alloc zero-fills; construct the C++ members in place (dealloc destroys them).
            new (&o->data) std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>>(data);
            new (&o->owner) std::weak_ptr<UIDrawable>(owner);
            new (&o->scene) std::weak_ptr<Scene>(scene);
            o->weakreflist = nullptr;
        });
}

Py_ssize_t UICollection::len(PyUICollectionObject* self) {
	return self->data->size();
}

PyObject* UICollection::getitem(PyUICollectionObject* self, Py_ssize_t index) {
	// build a Python version of item at self->data[index]
    //  Copy pasted::
    auto vec = self->data.get();
    if (!vec)
    {
        PyErr_SetString(PyExc_RuntimeError, "the collection store returned a null pointer");
        return NULL;
    }
    // Same two traps as setitem(): the old `while (index < 0) index += size()` spun
    // forever on an empty collection, and `index > size() - 1` underflowed to SIZE_MAX
    // when size() was 0 -- so the bounds check passed and we indexed an empty vector.
    Py_ssize_t size = static_cast<Py_ssize_t>(vec->size());
    if (index < 0) index += size;
    if (index < 0 || index >= size)
    {
        PyErr_SetString(PyExc_IndexError, "UICollection index out of range");
        return NULL;
    }
    auto target = (*vec)[index];
    return convertDrawableToPython(target);


}

int UICollection::setitem(PyUICollectionObject* self, Py_ssize_t index, PyObject* value) {
    auto vec = self->data.get();
    if (!vec) {
        PyErr_SetString(PyExc_RuntimeError, "the collection store returned a null pointer");
        return -1;
    }
    
    // Handle negative indexing. NOT a `while (index < 0) index += size()` loop: on an
    // empty collection that adds zero forever, and `children[-1] = x` hung the engine.
    Py_ssize_t size = static_cast<Py_ssize_t>(self->data->size());
    if (index < 0) index += size;

    // Bounds check
    if (index < 0 || index >= size) {
        PyErr_SetString(PyExc_IndexError, "UICollection assignment index out of range");
        return -1;
    }

    // Handle deletion
    if (value == NULL) {
        // #558: erase FIRST (holding the element): unlinking releases the identity pin, which can run
        // a subclass's __del__ (user code) that mutates this collection; `index` must be dead by then
        std::shared_ptr<UIDrawable> removed = (*self->data)[index];
        self->data->erase(self->data->begin() + index);
        // #122: Clear the parent (user code may run here: the collection is consistent)
        unlink_child(removed);
        // #288: Invalidate parent Frame's render cache
        auto owner_ptr = self->owner.lock();
        if (owner_ptr) {
            owner_ptr->markContentDirty();
        }
        return 0;
    }
    
    // Extract drawable from Python object (type-checks internally)
    std::shared_ptr<UIDrawable> new_drawable = extractDrawable(value);
    if (!new_drawable) {
        PyErr_SetString(PyExc_TypeError, "UICollection can only contain Drawable objects");
        return -1;
    }
    if (!can_link(self, new_drawable)) return -1;

    // #447: replace the element that is at `index` NOW. Hold a strong ref: unlinking
    // may release the last ref to its Python wrapper, whose dealloc drops the
    // wrapper's shared_ptr to it.
    std::shared_ptr<UIDrawable> old_drawable = (*vec)[index];
    if (old_drawable == new_drawable) return 0;
    int old_z_index = old_drawable->z_index;  // Preserve the z_index

    // #183: Remove from old parent, which may be a scene rather than a drawable. If
    // that is THIS collection, the erase shifts later elements, so find the target
    // again afterwards rather than trusting `index`.
    new_drawable->removeFromParent();
    auto pos = std::find(vec->begin(), vec->end(), old_drawable);
    if (pos == vec->end()) {  // removeFromParent ran user code (a __del__) that removed it
        PyErr_SetString(PyExc_ValueError, "the element being replaced left the collection");
        return -1;
    }
    index = pos - vec->begin();

    // Replace the element NOW, before anything below can run user code (#558): unlinking the old
    // element releases its identity pin, whose __del__ could mutate this collection
    (*vec)[index] = new_drawable;

    // The new element takes the replaced one's slot in the draw order, unless it was given a z_index (#552)
    if (!new_drawable->z_index_explicit) set_z(new_drawable, old_z_index);
    if (ChildZ* cz = collection_z(self)) cz->invalidate();   // the slot's element changed, so may the highest

    // #377: parent to the scene, not to a null owner, when this is a scene collection. Linked
    // BEFORE the old element is unlinked (#558): unlinking can run a __del__ that removes the new
    // element again, and a parent link made after that would pin an object the collection
    // no longer holds (a wrapper <-> pin cycle nothing can free).
    link_child(self, new_drawable);
    new_drawable->markParentChildrenNeedSort();   // #552: its z_index may differ from the slot's

    // #122: Clear parent of old element (user code may run here: the collection is consistent)
    unlink_child(old_drawable);

    // Mark scene as needing resort after replacing element
    McRFPy_API::markSceneNeedsSort();

    // #288: Invalidate parent Frame's render cache
    auto owner_ptr = self->owner.lock();
    if (owner_ptr) {
        owner_ptr->markContentDirty();
    }

    return 0;
}

int UICollection::contains(PyUICollectionObject* self, PyObject* value) {
    auto vec = self->data.get();
    if (!vec) {
        PyErr_SetString(PyExc_RuntimeError, "the collection store returned a null pointer");
        return -1;
    }
    
    // Extract drawable (returns nullptr for non-drawable types)
    std::shared_ptr<UIDrawable> search_drawable = extractDrawable(value);
    if (!search_drawable) {
        return 0;
    }
    
    // Search for the object by comparing C++ pointers
    for (const auto& drawable : *vec) {
        if (drawable.get() == search_drawable.get()) {
            return 1;  // Found
        }
    }
    
    return 0;  // Not found
}

PyObject* UICollection::concat(PyUICollectionObject* self, PyObject* other) {
    // Create a new Python list containing elements from both collections
    if (!PySequence_Check(other)) {
        PyErr_SetString(PyExc_TypeError, "can only concatenate sequence to UICollection");
        return NULL;
    }
    
    // #558: __len__ is user code that can change this collection: read our size AFTER it
    Py_ssize_t other_len = PySequence_Length(other);
    if (other_len == -1) {
        return NULL;  // Error already set
    }
    Py_ssize_t self_len = self->data->size();
    
    PyObject* result_list = PyList_New(self_len + other_len);
    if (!result_list) {
        return NULL;
    }
    
    // Add all elements from self
    for (Py_ssize_t i = 0; i < self_len; i++) {
        PyObject* item = convertDrawableToPython((*self->data)[i]);
        if (!item) {
            Py_DECREF(result_list);
            return NULL;
        }
        PyList_SET_ITEM(result_list, i, item);  // Steals reference
    }
    
    // Add all elements from other
    for (Py_ssize_t i = 0; i < other_len; i++) {
        PyObject* item = PySequence_GetItem(other, i);
        if (!item) {
            Py_DECREF(result_list);
            return NULL;
        }
        PyList_SET_ITEM(result_list, self_len + i, item);  // Steals reference
    }
    
    return result_list;
}

PyObject* UICollection::inplace_concat(PyUICollectionObject* self, PyObject* other) {
    if (!PySequence_Check(other)) {
        PyErr_SetString(PyExc_TypeError, "can only concatenate sequence to UICollection");
        return NULL;
    }
    
    // First, validate ALL items in the sequence before modifying anything
    Py_ssize_t other_len = PySequence_Length(other);
    if (other_len == -1) {
        return NULL;  // Error already set
    }
    
    // Validate all items first
    for (Py_ssize_t i = 0; i < other_len; i++) {
        PyObject* item = PySequence_GetItem(other, i);
        if (!item) {
            return NULL;
        }
        
        // Type check - must be a UIDrawable subclass
        if (!PyObject_TypeCheck(item, &PyDrawableType)) {
            Py_DECREF(item);
            PyErr_Format(PyExc_TypeError,
                "UICollection can only contain Drawable objects; "
                "got %s at index %zd", Py_TYPE(item)->tp_name, i);
            return NULL;
        }
        Py_DECREF(item);
    }
    
    // All items validated, now we can safely add them
    for (Py_ssize_t i = 0; i < other_len; i++) {
        PyObject* item = PySequence_GetItem(other, i);
        if (!item) {
            return NULL;  // Shouldn't happen, but be safe
        }
        
        // Use the existing append method which handles z_index assignment
        PyObject* result = append(self, item);
        Py_DECREF(item);
        
        if (!result) {
            return NULL;  // append() failed
        }
        Py_DECREF(result);  // append returns Py_None
    }
    
    Py_INCREF(self);
    return (PyObject*)self;
}

PyObject* UICollection::subscript(PyUICollectionObject* self, PyObject* key) {
    if (PyLong_Check(key)) {
        // Single index - delegate to sq_item
        Py_ssize_t index = PyLong_AsSsize_t(key);
        if (index == -1 && PyErr_Occurred()) {
            return NULL;
        }
        return getitem(self, index);
    } else if (PySlice_Check(key)) {
        // Handle slice
        Py_ssize_t start, stop, step, slicelength;

        // #558: PySlice_GetIndicesEx evaluated the size BEFORE running the slice's __index__ (user
        // code that can change this collection): unpack first, adjust against the size after
        if (PySlice_Unpack(key, &start, &stop, &step) < 0) {
            return NULL;
        }
        slicelength = PySlice_AdjustIndices(self->data->size(), &start, &stop, step);

        PyObject* result_list = PyList_New(slicelength);
        if (!result_list) {
            return NULL;
        }
        
        for (Py_ssize_t i = 0, cur = start; i < slicelength; i++, cur += step) {
            PyObject* item = convertDrawableToPython((*self->data)[cur]);
            if (!item) {
                Py_DECREF(result_list);
                return NULL;
            }
            PyList_SET_ITEM(result_list, i, item);  // Steals reference
        }
        
        return result_list;
    } else {
        PyErr_Format(PyExc_TypeError, "UICollection indices must be integers or slices, not %.200s",
                     Py_TYPE(key)->tp_name);
        return NULL;
    }
}

int UICollection::ass_subscript(PyUICollectionObject* self, PyObject* key, PyObject* value) {
    if (PyLong_Check(key)) {
        // Single index - delegate to sq_ass_item
        Py_ssize_t index = PyLong_AsSsize_t(key);
        if (index == -1 && PyErr_Occurred()) {
            return -1;
        }
        return setitem(self, index, value);
    } else if (PySlice_Check(key)) {
        // Handle slice assignment/deletion
        Py_ssize_t start, stop, step, slicelength;

        // #558: unpack the slice (its __index__ is user code) BEFORE reading the collection size
        if (PySlice_Unpack(key, &start, &stop, &step) < 0) {
            return -1;
        }

        if (value == NULL) {
            slicelength = PySlice_AdjustIndices(self->data->size(), &start, &stop, step);
            // Deletion
            if (step != 1) {
                // For non-contiguous slices, delete from highest to lowest to maintain indices
                std::vector<Py_ssize_t> indices;
                for (Py_ssize_t i = 0, cur = start; i < slicelength; i++, cur += step) {
                    indices.push_back(cur);
                }
                // Sort in descending order and delete
                std::sort(indices.begin(), indices.end(), std::greater<Py_ssize_t>());
                // #558: erase first, holding the removed elements; unlinking a child releases its
                // identity pin, which can run a subclass's __del__ (user code) that mutates this
                // collection -- every index and iterator must be dead by then
                std::vector<std::shared_ptr<UIDrawable>> removed;
                for (Py_ssize_t idx : indices) {
                    removed.push_back((*self->data)[idx]);
                    self->data->erase(self->data->begin() + idx);
                }
                // #377: unlink -- a slice delete used to leave the removed child pointing at a
                // parent that no longer contains it
                for (auto& d : removed) unlink_child(d);
            } else {
                // Contiguous slice - can delete in one go. An empty slice written backwards
                // (del c[3:1]) keeps start > stop: a reversed range to erase is UB (#667)
                if (stop < start) stop = start;
                std::vector<std::shared_ptr<UIDrawable>> removed(self->data->begin() + start,
                                                                  self->data->begin() + stop);
                self->data->erase(self->data->begin() + start, self->data->begin() + stop);
                for (auto& d : removed) unlink_child(d);  // user code may run here: nothing is live
            }
            
            // Mark scene as needing resort after slice deletion
            McRFPy_API::markSceneNeedsSort();
            // #288: Invalidate parent Frame's render cache
            {
                auto owner_ptr = self->owner.lock();
                if (owner_ptr) {
                    owner_ptr->markContentDirty();
                }
            }

            return 0;
        } else {
            // Assignment
            if (!PySequence_Check(value)) {
                PyErr_SetString(PyExc_TypeError, "can only assign sequence to slice");
                return -1;
            }
            
            Py_ssize_t value_len = PySequence_Length(value);
            if (value_len == -1) {
                return -1;
            }
            
            // Validate all items first
            std::vector<std::shared_ptr<UIDrawable>> new_items;
            for (Py_ssize_t i = 0; i < value_len; i++) {
                PyObject* item = PySequence_GetItem(value, i);
                if (!item) {
                    return -1;
                }
                
                // Type check and extract C++ object
                std::shared_ptr<UIDrawable> drawable = extractDrawable(item);
                if (!drawable) {
                    Py_DECREF(item);
                    PyErr_Format(PyExc_TypeError,
                        "UICollection can only contain Drawable objects; "
                        "got %s at index %zd", Py_TYPE(item)->tp_name, i);
                    return -1;
                }
                
                Py_DECREF(item);
                if (!can_link(self, drawable)) return -1;
                if (std::find(new_items.begin(), new_items.end(), drawable) != new_items.end()) {
                    PyErr_SetString(PyExc_ValueError,
                        "UICollection slice assignment: the same drawable appears twice");
                    return -1;
                }
                new_items.push_back(drawable);
            }
            
            // #558: the collection size only now, after every conversion above
            slicelength = PySlice_AdjustIndices(self->data->size(), &start, &stop, step);

            if (step != 1 && slicelength != value_len) {
                PyErr_Format(PyExc_ValueError,
                    "attempt to assign sequence of size %zd to extended slice of size %zd",
                    value_len, slicelength);
                return -1;
            }

            // #377: build the post-assignment contents as an independent vector before
            // touching anything. An incoming item may already be a member of THIS
            // collection, and detaching it from its old parent mutates the very vector
            // we would otherwise be indexing into -- shifting `start`/`stop` out from
            // under the erase. Assembling a copy first makes aliasing a non-issue.
            //
            // `previous` also holds a strong ref to every displaced element, so
            // unlinking one (which may release the last ref to its Python wrapper,
            // whose dealloc drops the wrapper's shared_ptr) cannot free it under us.
            //
            // #447: an incoming item that is already a member outside the slice MOVES
            // into it -- its old slot is dropped, never duplicated.
            std::vector<std::shared_ptr<UIDrawable>> previous = *self->data;
            auto incoming = [&](const std::shared_ptr<UIDrawable>& d) {
                return std::find(new_items.begin(), new_items.end(), d) != new_items.end();
            };
            std::vector<std::shared_ptr<UIDrawable>> result;

            if (step == 1) {
                if (slicelength == value_len) {
                    for (Py_ssize_t i = 0; i < slicelength; i++) {
                        if (!new_items[i]->z_index_explicit) set_z(new_items[i], previous[start + i]->z_index);  // #552
                    }
                }
                for (Py_ssize_t k = 0; k < start; k++)
                    if (!incoming(previous[k])) result.push_back(previous[k]);
                result.insert(result.end(), new_items.begin(), new_items.end());
                // A reversed slice (stop < start) is empty at `start`: the tail begins there (#667).
                for (Py_ssize_t k = std::max(start, stop); k < static_cast<Py_ssize_t>(previous.size()); k++)
                    if (!incoming(previous[k])) result.push_back(previous[k]);
            } else {
                std::vector<std::shared_ptr<UIDrawable>> slots = previous;
                std::vector<bool> assigned(slots.size(), false);
                for (Py_ssize_t i = 0, cur = start; i < slicelength; i++, cur += step) {
                    if (!new_items[i]->z_index_explicit) set_z(new_items[i], previous[cur]->z_index);  // #552
                    slots[cur] = new_items[i];
                    assigned[cur] = true;
                }
                for (size_t k = 0; k < slots.size(); k++)
                    if (assigned[k] || !incoming(slots[k])) result.push_back(slots[k]);
            }

            auto contains_ptr = [](const std::vector<std::shared_ptr<UIDrawable>>& v,
                                   const UIDrawable* p) {
                return std::any_of(v.begin(), v.end(),
                                   [p](const std::shared_ptr<UIDrawable>& e) { return e.get() == p; });
            };

            // Detach incoming items from whatever parent they had. Safe to do now:
            // this can only mutate `*self->data`, which we are about to overwrite.
            for (auto& item : new_items) {
                item->removeFromParent();
            }

            *self->data = result;

            // Link the members first (#558): unlinking a displaced item can run a __del__ that
            // empties the collection, and a link made after that would pin a non-member.
            for (auto& item : result) {
                link_child(self, item);
            }
            for (auto& item : new_items) item->markParentChildrenNeedSort();   // #552
            if (ChildZ* cz = collection_z(self)) cz->invalidate();             // membership changed wholesale
            // Anything the slice displaced is no longer a member -- drop its parent link.
            for (auto& old_item : previous) {
                if (!contains_ptr(result, old_item.get())) {
                    unlink_child(old_item);
                }
            }


            // Mark scene as needing resort after slice assignment
            McRFPy_API::markSceneNeedsSort();
            // #288: Invalidate parent Frame's render cache
            {
                auto owner_ptr = self->owner.lock();
                if (owner_ptr) {
                    owner_ptr->markContentDirty();
                }
            }

            return 0;
        }
    } else {
        PyErr_Format(PyExc_TypeError, "UICollection indices must be integers or slices, not %.200s",
                     Py_TYPE(key)->tp_name);
        return -1;
    }
}

PyMappingMethods UICollection::mpmethods = {
    .mp_length = (lenfunc)UICollection::len,
    .mp_subscript = (binaryfunc)UICollection::subscript,
    .mp_ass_subscript = (objobjargproc)UICollection::ass_subscript
};

PySequenceMethods UICollection::sqmethods = {
	.sq_length = (lenfunc)UICollection::len,
	.sq_concat = (binaryfunc)UICollection::concat,
	.sq_repeat = NULL,
	.sq_item = (ssizeargfunc)UICollection::getitem,
	.was_sq_slice = NULL,
	.sq_ass_item = (ssizeobjargproc)UICollection::setitem,
	.was_sq_ass_slice = NULL,
	.sq_contains = (objobjproc)UICollection::contains,
	.sq_inplace_concat = (binaryfunc)UICollection::inplace_concat,
	.sq_inplace_repeat = NULL
};


PyObject* UICollection::append(PyUICollectionObject* self, PyObject* o)
{
	// if not UIDrawable subclass, reject it
	// self->data->push_back( c++ object inside o );

    // Extract drawable from Python object
    std::shared_ptr<UIDrawable> drawable = extractDrawable(o);
    if (!drawable) {
        PyErr_SetString(PyExc_TypeError, "Only Drawable objects can be added to UICollection");
        return NULL;
    }

    if (!can_link(self, drawable)) return NULL;

    // #183: Remove from old parent (drawable or scene)
    drawable->removeFromParent();

    // A drawable that was given a z_index keeps it (#552); any other goes on top of what is already
    // here, which is what makes insertion order the draw order. Computed after the detach, so a
    // drawable moving within this collection does not count itself.
    ChildZ* cz = collection_z(self);
    const bool was_empty = self->data->empty();
    if (!drawable->z_index_explicit) drawable->z_index = cz ? cz->next_auto(*self->data) : ChildZ::next_auto_uncached(*self->data);

    // #183: Set new parent - either scene or drawable
    link_child(self, drawable);

    self->data->push_back(drawable);
    if (cz) cz->added(drawable->z_index, was_empty);

    // Mark scene (and a Frame/Grid owner) as needing resort after adding element
    McRFPy_API::markSceneNeedsSort();
    drawable->markParentChildrenNeedSort();

    // #288: Invalidate parent Frame's render cache
    auto owner_ptr = self->owner.lock();
    if (owner_ptr) {
        owner_ptr->markContentDirty();
    }

    Py_INCREF(Py_None);
    return Py_None;
}

PyObject* UICollection::extend(PyUICollectionObject* self, PyObject* iterable)
{
    // Accept any iterable of UIDrawable objects
    PyObject* iterator = PyObject_GetIter(iterable);
    if (iterator == NULL) {
        PyErr_SetString(PyExc_TypeError, "UICollection.extend requires an iterable");
        return NULL;
    }
    
    std::shared_ptr<UIDrawable> owner_ptr = self->owner.lock();

    // #442: validate every item before adding any, so a bad item (wrong type, or an
    // ancestor of this collection's owner) leaves the collection untouched. Moving
    // an accepted item cannot change the owner's ancestry: it is not on that chain.
    std::vector<std::shared_ptr<UIDrawable>> items;
    PyObject* item;
    while ((item = PyIter_Next(iterator)) != NULL) {
        std::shared_ptr<UIDrawable> drawable = extractDrawable(item);
        Py_DECREF(item);
        if (!drawable) {
            Py_DECREF(iterator);
            PyErr_SetString(PyExc_TypeError, "All items must be Drawable objects");
            return NULL;
        }
        if (!can_link(self, drawable)) {
            Py_DECREF(iterator);
            return NULL;
        }
        if (std::find(items.begin(), items.end(), drawable) != items.end()) {  // #447
            Py_DECREF(iterator);
            PyErr_SetString(PyExc_ValueError, "UICollection.extend: the same drawable appears twice");
            return NULL;
        }
        items.push_back(drawable);
    }

    Py_DECREF(iterator);

    // Check if iteration ended due to an error
    if (PyErr_Occurred()) {
        return NULL;
    }

    // Detach everything first, so the highest z_index is that of what stays (#552).
    for (auto& drawable : items) drawable->removeFromParent();
    ChildZ* cz = collection_z(self);
    for (auto& drawable : items) {
        const bool was_empty = self->data->empty();
        if (!drawable->z_index_explicit) drawable->z_index = cz ? cz->next_auto(*self->data) : ChildZ::next_auto_uncached(*self->data);
        // #377: was setParent(owner_ptr), which unparented the drawable outright on a
        // scene collection (no owner drawable => owner.lock() is null)
        link_child(self, drawable);
        self->data->push_back(drawable);
        drawable->markParentChildrenNeedSort();
        if (cz) cz->added(drawable->z_index, was_empty);
    }
    
    // Mark scene as needing resort after adding elements
    McRFPy_API::markSceneNeedsSort();

    // #288: Invalidate parent Frame's render cache
    if (owner_ptr) {
        owner_ptr->markContentDirty();
    }

    Py_INCREF(Py_None);
    return Py_None;
}

PyObject* UICollection::remove(PyUICollectionObject* self, PyObject* o)
{
    auto vec = self->data.get();
    if (!vec) {
        PyErr_SetString(PyExc_RuntimeError, "Collection data is null");
        return NULL;
    }

    // Extract drawable from Python object
    std::shared_ptr<UIDrawable> search_drawable = extractDrawable(o);
    if (!search_drawable) {
        PyErr_SetString(PyExc_TypeError,
            "UICollection.remove requires a Drawable object");
        return NULL;
    }

    // Search for the object and remove first occurrence
    for (auto it = vec->begin(); it != vec->end(); ++it) {
        if (it->get() == search_drawable.get()) {
            // #122: Clear the parent before removing
            unlink_child(*it);
            vec->erase(it);
            McRFPy_API::markSceneNeedsSort();
            // #288: Invalidate parent Frame's render cache
            auto owner_ptr = self->owner.lock();
            if (owner_ptr) {
                owner_ptr->markContentDirty();
            }
            Py_RETURN_NONE;
        }
    }

    PyErr_SetString(PyExc_ValueError, "element not in UICollection");
    return NULL;
}

PyObject* UICollection::pop(PyUICollectionObject* self, PyObject* args)
{
    Py_ssize_t index = -1;  // Default to last element

    if (!PyArg_ParseTuple(args, "|n", &index)) {
        return NULL;
    }

    auto vec = self->data.get();
    if (!vec) {
        PyErr_SetString(PyExc_RuntimeError, "Collection data is null");
        return NULL;
    }

    if (vec->empty()) {
        PyErr_SetString(PyExc_IndexError, "pop from empty UICollection");
        return NULL;
    }

    // Handle negative indexing
    Py_ssize_t size = static_cast<Py_ssize_t>(vec->size());
    if (index < 0) {
        index += size;
    }

    if (index < 0 || index >= size) {
        PyErr_SetString(PyExc_IndexError, "pop index out of range");
        return NULL;
    }

    // Get the element before removing
    std::shared_ptr<UIDrawable> drawable = (*vec)[index];

    // #558: take the Python wrapper FIRST (it keeps the object, and its __del__, from running at the
    // unlink below), remove the element from the vector, and only then unlink: releasing the identity
    // pin can run user code that mutates this collection, so no index may outlive the erase
    PyObject* result = convertDrawableToPython(drawable);
    if (!result) return NULL;

    vec->erase(vec->begin() + index);

    // #122: Clear the parent
    unlink_child(drawable);

    McRFPy_API::markSceneNeedsSort();

    // #288: Invalidate parent Frame's render cache
    auto owner_ptr = self->owner.lock();
    if (owner_ptr) {
        owner_ptr->markContentDirty();
    }

    return result;
}

// #418: the same per-item teardown as remove()/pop(), for every member at once.
PyObject* UICollection::clear(PyUICollectionObject* self, PyObject* Py_UNUSED(ignored))
{
    auto vec = self->data.get();
    if (!vec) {
        PyErr_SetString(PyExc_RuntimeError, "Collection data is null");
        return NULL;
    }
    if (vec->empty()) Py_RETURN_NONE;

    // Take the members out first: unlinking releases pins, and a freed wrapper can run
    // Python (a weakref callback, __del__) that edits this collection mid-loop. `removed`
    // keeps every drawable alive until the loop is done (see unlink_child).
    std::vector<std::shared_ptr<UIDrawable>> removed;
    removed.swap(*vec);
    for (auto& drawable : removed) unlink_child(drawable);

    McRFPy_API::markSceneNeedsSort();
    if (auto owner_ptr = self->owner.lock()) owner_ptr->markContentDirty();  // #288
    Py_RETURN_NONE;
}

PyObject* UICollection::insert(PyUICollectionObject* self, PyObject* args)
{
    Py_ssize_t index;
    PyObject* o;

    if (!PyArg_ParseTuple(args, "nO", &index, &o)) {
        return NULL;
    }

    auto vec = self->data.get();
    if (!vec) {
        PyErr_SetString(PyExc_RuntimeError, "Collection data is null");
        return NULL;
    }

    // Extract drawable from Python object
    std::shared_ptr<UIDrawable> drawable = extractDrawable(o);
    if (!drawable) {
        PyErr_SetString(PyExc_TypeError,
            "UICollection.insert requires a Drawable object");
        return NULL;
    }

    if (!can_link(self, drawable)) return NULL;

    // #183: Remove from old parent, which may be a scene rather than a drawable.
    // Do this BEFORE resolving the index: if the drawable is already a member of
    // THIS collection, detaching it erases it from `vec`, and an index clamped
    // against the old size could then land one past the end.
    drawable->removeFromParent();

    // Handle negative indexing and clamping (Python list.insert behavior)
    Py_ssize_t size = static_cast<Py_ssize_t>(vec->size());
    if (index < 0) {
        index += size;
        if (index < 0) {
            index = 0;
        }
    } else if (index > size) {
        index = size;
    }

    // #377: parent to the scene, not to a null owner, when this is a scene collection
    link_child(self, drawable);

    // Insert at position
    const bool was_empty = vec->empty();
    vec->insert(vec->begin() + index, drawable);
    if (ChildZ* cz = collection_z(self)) cz->added(drawable->z_index, was_empty);   // #552

    McRFPy_API::markSceneNeedsSort();
    drawable->markParentChildrenNeedSort();  // #552

    // #288: Invalidate parent Frame's render cache
    auto owner_ptr2 = self->owner.lock();
    if (owner_ptr2) {
        owner_ptr2->markContentDirty();
    }

    Py_RETURN_NONE;
}

PyObject* UICollection::index_method(PyUICollectionObject* self, PyObject* value) {
    auto vec = self->data.get();
    if (!vec) {
        PyErr_SetString(PyExc_RuntimeError, "the collection store returned a null pointer");
        return NULL;
    }
    
    // Extract drawable from Python object
    std::shared_ptr<UIDrawable> search_drawable = extractDrawable(value);
    if (!search_drawable) {
        PyErr_SetString(PyExc_TypeError, "UICollection.index requires a Drawable object");
        return NULL;
    }
    
    // Search for the object
    for (size_t i = 0; i < vec->size(); i++) {
        if ((*vec)[i].get() == search_drawable.get()) {
            return PyLong_FromSsize_t(i);
        }
    }
    
    PyErr_SetString(PyExc_ValueError, "value not in UICollection");
    return NULL;
}

PyObject* UICollection::count(PyUICollectionObject* self, PyObject* value) {
    auto vec = self->data.get();
    if (!vec) {
        PyErr_SetString(PyExc_RuntimeError, "the collection store returned a null pointer");
        return NULL;
    }
    
    // Extract drawable (returns nullptr for non-drawable types)
    std::shared_ptr<UIDrawable> search_drawable = extractDrawable(value);
    if (!search_drawable) {
        return PyLong_FromLong(0);
    }
    
    // Count occurrences
    Py_ssize_t count = 0;
    for (const auto& drawable : *vec) {
        if (drawable.get() == search_drawable.get()) {
            count++;
        }
    }
    
    return PyLong_FromSsize_t(count);
}

// Helper function to match names with optional wildcard support
static bool matchName(const std::string& name, const std::string& pattern) {
    // Check for wildcard pattern
    if (pattern.find('*') != std::string::npos) {
        // Simple wildcard matching: only support * at start, end, or both
        if (pattern == "*") {
            return true;  // Match everything
        } else if (pattern.front() == '*' && pattern.back() == '*' && pattern.length() > 2) {
            // *substring* - contains match
            std::string substring = pattern.substr(1, pattern.length() - 2);
            return name.find(substring) != std::string::npos;
        } else if (pattern.front() == '*') {
            // *suffix - ends with
            std::string suffix = pattern.substr(1);
            return name.length() >= suffix.length() &&
                   name.compare(name.length() - suffix.length(), suffix.length(), suffix) == 0;
        } else if (pattern.back() == '*') {
            // prefix* - starts with
            std::string prefix = pattern.substr(0, pattern.length() - 1);
            return name.compare(0, prefix.length(), prefix) == 0;
        }
        // For more complex patterns, fall back to exact match
        return name == pattern;
    }
    // Exact match
    return name == pattern;
}

PyObject* UICollection::find(PyUICollectionObject* self, PyObject* args, PyObject* kwds) {
    const char* name = nullptr;
    int recursive = 0;

    static const char* kwlist[] = {"name", "recursive", NULL};

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "s|p", const_cast<char**>(kwlist),
                                     &name, &recursive)) {
        return NULL;
    }

    auto vec = self->data.get();
    if (!vec) {
        PyErr_SetString(PyExc_RuntimeError, "Collection data is null");
        return NULL;
    }

    std::string pattern(name);
    bool has_wildcard = (pattern.find('*') != std::string::npos);

    if (has_wildcard) {
        // Return list of all matches
        PyObject* results = PyList_New(0);
        if (!results) return NULL;

        for (auto& drawable : *vec) {
            if (matchName(drawable->name, pattern)) {
                PyObject* py_drawable = convertDrawableToPython(drawable);
                if (!py_drawable) {
                    Py_DECREF(results);
                    return NULL;
                }
                if (PyList_Append(results, py_drawable) < 0) {
                    Py_DECREF(py_drawable);
                    Py_DECREF(results);
                    return NULL;
                }
                Py_DECREF(py_drawable);  // PyList_Append increfs
            }

            // Recursive search into Frame children
            if (recursive && isFrameKind(drawable->derived_type())) {
                auto frame = std::static_pointer_cast<UIFrame>(drawable);
                // #430: recurse through the child Frame's own children collection
                // (cached on its children_serial, so this is `frame.children`).
                PyUICollectionObject* child_coll = (PyUICollectionObject*)UICollection::pyobject_for(
                    frame->children_serial, frame->children, frame, {});
                if (!child_coll) {
                    Py_DECREF(results);
                    return NULL;
                }
                PyObject* child_results = find(child_coll, args, kwds);
                Py_DECREF(child_coll);
                if (!child_results) {
                    Py_DECREF(results);
                    return NULL;
                }
                // Extend results with child results (wildcard find returns a list)
                Py_ssize_t start = PyList_GET_SIZE(results);
                int rc = PyList_SetSlice(results, start, start, child_results);
                Py_DECREF(child_results);
                if (rc < 0) {
                    Py_DECREF(results);
                    return NULL;
                }
            }
        }

        return results;
    } else {
        // Return first exact match or None
        for (auto& drawable : *vec) {
            if (drawable->name == pattern) {
                return convertDrawableToPython(drawable);
            }

            // Recursive search into Frame children
            if (recursive && isFrameKind(drawable->derived_type())) {
                auto frame = std::static_pointer_cast<UIFrame>(drawable);
                // #430: the child Frame's own (cached) children collection.
                PyUICollectionObject* child_coll = (PyUICollectionObject*)UICollection::pyobject_for(
                    frame->children_serial, frame->children, frame, {});
                if (!child_coll) return NULL;
                PyObject* result = find(child_coll, args, kwds);
                Py_DECREF(child_coll);
                if (!result) return NULL;
                if (result != Py_None) {
                    return result;
                }
                Py_DECREF(result);
            }
        }

        Py_RETURN_NONE;
    }
}

PyMethodDef UICollection::methods[] = {
	{"append", (PyCFunction)UICollection::append, METH_O,
	 MCRF_METHOD(UICollection, append,
	     MCRF_SIG("(element: Drawable)", "None"),
	     MCRF_DESC("Add an element to the end of the collection.")
	     MCRF_ARGS_START
	     MCRF_ARG("element", "Drawable object to add")
	 )},
	{"extend", (PyCFunction)UICollection::extend, METH_O,
	 MCRF_METHOD(UICollection, extend,
	     MCRF_SIG("(iterable: Iterable[Drawable])", "None"),
	     MCRF_DESC("Add all elements from an iterable to the collection.")
	     MCRF_ARGS_START
	     MCRF_ARG("iterable", "Iterable of Drawable objects to add")
	 )},
	{"insert", (PyCFunction)UICollection::insert, METH_VARARGS,
	 MCRF_METHOD(UICollection, insert,
	     MCRF_SIG("(index: int, element: Drawable)", "None"),
	     MCRF_DESC("Insert element at index. Like list.insert(), indices past the end append.")
	     MCRF_ARGS_START
	     MCRF_ARG("index", "Position at which to insert the element")
	     MCRF_ARG("element", "Drawable object to insert")
	     MCRF_NOTE("If using z_index for sorting, insertion order may not persist after the next render. Use name-based .find() for stable element access.")
	 )},
	{"remove", (PyCFunction)UICollection::remove, METH_O,
	 MCRF_METHOD(UICollection, remove,
	     MCRF_SIG("(element: Drawable)", "None"),
	     MCRF_DESC("Remove first occurrence of element.")
	     MCRF_ARGS_START
	     MCRF_ARG("element", "Drawable object to remove")
	     MCRF_RAISES("ValueError", "If the element is not in the collection")
	 )},
	{"pop", (PyCFunction)UICollection::pop, METH_VARARGS,
	 MCRF_METHOD(UICollection, pop,
	     MCRF_SIG("(index: int = -1)", "Drawable"),
	     MCRF_DESC("Remove and return element at index (default: last element).")
	     MCRF_ARGS_START
	     MCRF_ARG("index", "Position of element to remove (default -1 = last)")
	     MCRF_RETURNS("Drawable: the removed element")
	     MCRF_RAISES("IndexError", "If the collection is empty or index is out of range")
	     MCRF_NOTE("If using z_index for sorting, indices may shift after render. Use name-based .find() for stable element access.")
	 )},
	{"clear", (PyCFunction)UICollection::clear, METH_NOARGS,
	 MCRF_METHOD(UICollection, clear,
	     MCRF_SIG("()", "None"),
	     MCRF_DESC("Remove every element. Each one is unparented, as with remove().")
	     MCRF_RETURNS("None")
	 )},
	{"index", (PyCFunction)UICollection::index_method, METH_O,
	 MCRF_METHOD(UICollection, index,
	     MCRF_SIG("(element: Drawable)", "int"),
	     MCRF_DESC("Return index of first occurrence of element.")
	     MCRF_ARGS_START
	     MCRF_ARG("element", "Drawable object to search for")
	     MCRF_RETURNS("int: index of the first occurrence")
	     MCRF_RAISES("ValueError", "If the element is not in the collection")
	 )},
	{"count", (PyCFunction)UICollection::count, METH_O,
	 MCRF_METHOD(UICollection, count,
	     MCRF_SIG("(element: Drawable)", "int"),
	     MCRF_DESC("Count occurrences of element in the collection.")
	     MCRF_ARGS_START
	     MCRF_ARG("element", "Drawable object to count")
	     MCRF_RETURNS("int: number of occurrences")
	 )},
	{"find", (PyCFunction)UICollection::find, METH_VARARGS | METH_KEYWORDS,
	 MCRF_METHOD(UICollection, find,
	     MCRF_SIG("(name: str, recursive: bool = False)", "Drawable | list | None"),
	     MCRF_DESC("Find elements by name. Supports wildcard patterns.")
	     MCRF_ARGS_START
	     MCRF_ARG("name", "Name to search for. Use 'exact' for exact match, 'prefix*', '*suffix', or '*substring*' for wildcard matches")
	     MCRF_ARG("recursive", "If True, search in Frame children recursively")
	     MCRF_RETURNS("Single Drawable for exact match, list for wildcard match, None if not found")
	 )},
	{NULL, NULL, 0, NULL}
};

PyObject* UICollection::repr(PyUICollectionObject* self)
{
	std::ostringstream ss;
	if (!self->data) ss << "<UICollection (invalid internal object)>";
	else {
	    ss << "<UICollection (" << self->data->size() << " objects: ";
	    
	    // Count each type
	    int frame_count = 0, caption_count = 0, sprite_count = 0, grid_count = 0, other_count = 0;
	    for (auto& item : *self->data) {
	        // #366: detect grid-ness with the asGridData() virtual (#355), not
	        // derived_type(). Every mcrfpy.Grid in a collection is a UIGRIDVIEW --
	        // the UIGRID arm this used to key on has not appeared in a scene graph
	        // since #252, so grids were tallied as "other".
	        if (item->asGridData()) { grid_count++; continue; }
	        switch(item->derived_type()) {
	            case PyObjectsEnum::UIFRAME: case PyObjectsEnum::UISCROLLVIEW: frame_count++; break;
	            case PyObjectsEnum::UICAPTION: caption_count++; break;
	            case PyObjectsEnum::UISPRITE: sprite_count++; break;
	            default: other_count++; break;
	        }
	    }
	    
	    // Build type summary
	    bool first = true;
	    if (frame_count > 0) {
	        ss << frame_count << " Frame" << (frame_count > 1 ? "s" : "");
	        first = false;
	    }
	    if (caption_count > 0) {
	        if (!first) ss << ", ";
	        ss << caption_count << " Caption" << (caption_count > 1 ? "s" : "");
	        first = false;
	    }
	    if (sprite_count > 0) {
	        if (!first) ss << ", ";
	        ss << sprite_count << " Sprite" << (sprite_count > 1 ? "s" : "");
	        first = false;
	    }
	    if (grid_count > 0) {
	        if (!first) ss << ", ";
	        ss << grid_count << " Grid" << (grid_count > 1 ? "s" : "");
	        first = false;
	    }
	    if (other_count > 0) {
	        if (!first) ss << ", ";
	        ss << other_count << " UIDrawable" << (other_count > 1 ? "s" : "");
	    }
	    
	    ss << ")>";
	}
	std::string repr_str = ss.str();
	return PyUnicode_DecodeUTF8(repr_str.c_str(), repr_str.size(), "replace");
}

void UICollection::release_view(PyUICollectionObject* self)
{
    self->data = std::make_shared<std::vector<std::shared_ptr<UIDrawable>>>();
    self->owner.reset();
    self->scene.reset();
}

int UICollection::init(PyUICollectionObject* self, PyObject* args, PyObject* kwds)
{
    PyErr_SetString(PyExc_TypeError, "UICollection cannot be instantiated: a C++ data source is required.");
    return -1;
}

PyObject* UICollection::iter(PyUICollectionObject* self)
{
    // Use the iterator type directly from namespace (#189 - type not exported to module)
    PyTypeObject* iterType = &PyUICollectionIterType;

    // Allocate new iterator instance
    PyUICollectionIterObject* iterObj = (PyUICollectionIterObject*)iterType->tp_alloc(iterType, 0);

    if (iterObj == NULL) {
        return NULL;  // Failed to allocate memory for the iterator object
    }

    iterObj->data = self->data;
    iterObj->index = 0;
    iterObj->start_size = self->data->size();

    return (PyObject*)iterObj;
}
