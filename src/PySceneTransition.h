#pragma once
// PySceneTransition.h -- mcrfpy.SceneTransition (#725): what Window.transition and
// mcrfpy.transition return while a window's scene transition (EngineWindow::transition) runs.
// An immutable snapshot, made at each read; no transition is None. Not to be confused with
// PyTransition.h, the mcrfpy.Transition enum of effects.

#include "Common.h"
#include "Python.h"

namespace mcrf { struct EngineWindow; }

typedef struct {
    PyObject_HEAD
    PyObject* target;   // the Scene being switched to (strong)
    double duration;
    double elapsed;
} PySceneTransitionObject;

class PySceneTransition
{
public:
    // The window's transition in progress, or None. New reference.
    static PyObject* of(const mcrf::EngineWindow& window);

    static PyObject* repr(PySceneTransitionObject* self);
    static int traverse(PySceneTransitionObject* self, visitproc visit, void* arg);
    static int clear(PySceneTransitionObject* self);
    static void dealloc(PySceneTransitionObject* self);

    static PyObject* get_target(PySceneTransitionObject* self, void* closure);
    static PyObject* get_duration(PySceneTransitionObject* self, void* closure);
    static PyObject* get_elapsed(PySceneTransitionObject* self, void* closure);
    static PyGetSetDef getsetters[];
};

namespace mcrfpydef {
    inline PyTypeObject PySceneTransitionType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.SceneTransition",
        .tp_basicsize = sizeof(PySceneTransitionObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)PySceneTransition::dealloc,
        .tp_repr = (reprfunc)PySceneTransition::repr,
        .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_HAVE_GC,
        .tp_doc = PyDoc_STR(
            "A scene transition in progress, as it was when it was read from mcrfpy.transition "
            "(or Window.transition); read that again for the current one. Not constructed.\n\n"
            "Until the transition ends, current_scene is the scene being left.\n\n"
            "Properties:\n"
            "    target (Scene, read-only): The scene being switched to.\n"
            "    duration (float, read-only): How long the whole transition takes, in seconds.\n"
            "    elapsed (float, read-only): How much of it had passed, in seconds.\n\n"
            "Example:\n"
            "    t = mcrfpy.transition\n"
            "    if t is not None:\n"
            "        print(f'going to {t.target.name}, {t.duration - t.elapsed:.1f} s left')\n"),
        .tp_traverse = (traverseproc)PySceneTransition::traverse,
        .tp_clear = (inquiry)PySceneTransition::clear,
        .tp_getset = PySceneTransition::getsetters,
        .tp_new = nullptr,   // made by PySceneTransition::of() only
    };
}
