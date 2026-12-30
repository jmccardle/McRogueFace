// PySceneTransition.cpp -- PySceneTransition.h (#725).

#include "PySceneTransition.h"
#include "EngineWindow.h"
#include "McRFPy_Doc.h"
#include "PySceneObject.h"
#include "PyWrap.h"

PyObject* PySceneTransition::of(const mcrf::EngineWindow& window)
{
    const SceneTransition& t = window.transition;
    if (t.type == TransitionType::None) Py_RETURN_NONE;
    mcrf::PyRef target(PySceneClass::get_scene_by_name(t.toScene));
    if (!target) {
        // Unregistering a scene cancels the transition to it, so this is an engine bug.
        PyErr_Format(PyExc_RuntimeError, "the transition's target scene '%s' is not registered",
                     t.toScene.c_str());
        return nullptr;
    }
    auto* type = &mcrfpydef::PySceneTransitionType;
    auto* self = (PySceneTransitionObject*)type->tp_alloc(type, 0);
    if (!self) return nullptr;
    self->target = target.release();
    self->duration = t.duration;
    self->elapsed = t.elapsed;
    return (PyObject*)self;
}

PyObject* PySceneTransition::repr(PySceneTransitionObject* self)
{
    mcrf::PyRef duration(PyFloat_FromDouble(self->duration)), elapsed(PyFloat_FromDouble(self->elapsed));
    if (!duration || !elapsed) return nullptr;
    return PyUnicode_FromFormat("<SceneTransition target=%R duration=%R elapsed=%R>",
                                self->target ? self->target : Py_None, duration.get(), elapsed.get());
}

int PySceneTransition::traverse(PySceneTransitionObject* self, visitproc visit, void* arg)
{
    Py_VISIT(self->target);
    return 0;
}

int PySceneTransition::clear(PySceneTransitionObject* self)
{
    Py_CLEAR(self->target);
    return 0;
}

void PySceneTransition::dealloc(PySceneTransitionObject* self)
{
    PyObject_GC_UnTrack(self);
    clear(self);
    Py_TYPE(self)->tp_free((PyObject*)self);
}

PyObject* PySceneTransition::get_target(PySceneTransitionObject* self, void*)
{
    return Py_NewRef(self->target ? self->target : Py_None);   // null only once the GC cleared it
}

PyObject* PySceneTransition::get_duration(PySceneTransitionObject* self, void*)
{
    return PyFloat_FromDouble(self->duration);
}

PyObject* PySceneTransition::get_elapsed(PySceneTransitionObject* self, void*)
{
    return PyFloat_FromDouble(self->elapsed);
}

PyGetSetDef PySceneTransition::getsetters[] = {
    {"target", (getter)get_target, NULL,
     MCRF_PROPERTY(target, "(Scene, read-only) The scene being switched to: the window's scene once "
                   "the transition ends."), NULL},
    {"duration", (getter)get_duration, NULL,
     MCRF_PROPERTY(duration, "(float, read-only) How long the whole transition takes, in seconds."), NULL},
    {"elapsed", (getter)get_elapsed, NULL,
     MCRF_PROPERTY(elapsed, "(float, read-only) How much of the transition had passed when this was read, "
                   "in seconds of the simulation clock."), NULL},
    {NULL}
};
