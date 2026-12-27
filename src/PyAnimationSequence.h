#pragma once
// #797: mcrfpy.AnimationChain, mcrfpy.AnimationGroup and mcrfpy.delay().

#include "Common.h"
#include "Python.h"
#include <memory>

class AnimationSequence;

typedef struct {
    PyObject_HEAD
    std::shared_ptr<AnimationSequence> data;
    PyObject* weakreflist;
} PyAnimationSequenceObject;

typedef struct {
    PyObject_HEAD
    double seconds;
} PyDelayObject;

class PyAnimationSequence {
public:
    static PyObject* pynew(PyTypeObject* type, PyObject* args, PyObject* kwds);
    static int init(PyAnimationSequenceObject* self, PyObject* args, PyObject* kwds);
    static void dealloc(PyAnimationSequenceObject* self);
    static int traverse(PyAnimationSequenceObject* self, visitproc visit, void* arg);
    static int clear(PyAnimationSequenceObject* self);
    static PyObject* repr(PyAnimationSequenceObject* self);

    static PyObject* start(PyAnimationSequenceObject* self, PyObject* Py_UNUSED(ignored));
    static PyObject* stop(PyAnimationSequenceObject* self, PyObject* Py_UNUSED(ignored));
    static PyObject* complete(PyAnimationSequenceObject* self, PyObject* Py_UNUSED(ignored));

    static PyObject* get_running(PyAnimationSequenceObject* self, void* closure);
    static PyObject* get_loop(PyAnimationSequenceObject* self, void* closure);
    static PyObject* get_duration(PyAnimationSequenceObject* self, void* closure);
    static PyObject* get_hold(PyAnimationSequenceObject* self, void* closure);   // #806

    // The wrapper of a C++ sequence: the live one (a subclass stays itself), else a new one.
    static PyObject* pyobject_for(const std::shared_ptr<AnimationSequence>& seq);

    // mcrfpy.delay(seconds) and mcrfpy.animation_sequences
    static PyObject* delay(PyObject* module, PyObject* arg);
    static PyObject* running_sequences();

    static PyMethodDef methods[];
    static PyGetSetDef getsetters[];
};

class PyDelay {
public:
    static PyObject* repr(PyDelayObject* self);
    static PyObject* get_seconds(PyDelayObject* self, void* closure);
    static PyGetSetDef getsetters[];
};

#define MCRF_ANIMATION_SEQUENCE_DOC_TAIL \
    "Each step is one of:\n" \
    "    (target, property, value, duration[, easing][, {'hold': seconds}]): exactly what\n" \
    "        target.animate(property, value, duration, easing, hold=...) takes, validated when\n" \
    "        the chain or group is made; the step takes its start value when it begins;\n" \
    "    mcrfpy.delay(seconds): waits;\n" \
    "    a callable: called with no arguments when the step begins (takes no time);\n" \
    "    an AnimationChain or AnimationGroup: nested (it is then started, stopped and\n" \
    "        completed only through the outermost one).\n\n" \
    "Args:\n" \
    "    *steps: The steps, at least one.\n" \
    "    loop (bool): Start over from the first step when the last ends. A looping chain or\n" \
    "        group needs steps that take time. Default False.\n" \
    "    callback (callable | None): Called with no arguments when it ends (never for a loop,\n" \
    "        nor after stop()). Default None.\n" \
    "    hold (float | None): Pose rate in seconds, as animate()'s hold=, for every step that\n" \
    "        sets none (nested chains and groups pass it on). Default None: continuous.\n\n" \
    "Runs on the simulation clock with no Python per step: time a step does not use carries\n" \
    "into the next, so a loop never drifts. Once started it is held by the engine until it\n" \
    "ends or is stopped (no reference needed). A step claims its (target, property) only\n" \
    "while it animates it, as animate() would: an animation running on it is replaced, as is\n" \
    "another chain or group's step. Delays, callables and the time between steps hold\n" \
    "nothing. Another claim on a property a step holds (animate(), a set_bone_pose(), this\n" \
    "sequence's own callable) cancels only that step: it writes nothing more, its time still\n" \
    "runs out, and the rest of the chain or group runs on as planned. animate() with\n" \
    "conflict_mode='queue' waits only for the step holding the property and is next in line:\n" \
    "it takes the property when that step ends, and a step beginning on it in that same\n" \
    "instant is cancelled instead (its time still runs out; later steps take it back as\n" \
    "usual). conflict_mode='error' raises only while a step holds it.\n" \
    "A group refuses two steps that animate the same (target, property). A raise in a step\n" \
    "or callback stops it and is reported like any callback's (#569).\n\n" \
    "Properties:\n" \
    "    running (bool, read-only): Started and not yet ended or stopped.\n" \
    "    loop (bool, read-only): Whether it starts over.\n" \
    "    duration (float, read-only): Seconds one pass takes.\n" \
    "    hold (float | None, read-only): The pose rate it gives steps that set none.\n\n"

namespace mcrfpydef {
    inline PyTypeObject PyAnimationChainType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.AnimationChain",
        .tp_basicsize = sizeof(PyAnimationSequenceObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)PyAnimationSequence::dealloc,
        .tp_repr = (reprfunc)PyAnimationSequence::repr,
        .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE | Py_TPFLAGS_HAVE_GC,
        .tp_doc = PyDoc_STR(
            "AnimationChain(*steps, loop: bool = False, callback: Callable | None = None, hold: float | None = None)\n\n"
            "Runs its steps one after another, in the engine.\n\n"
            MCRF_ANIMATION_SEQUENCE_DOC_TAIL
            "Example:\n"
            "    breathe = mcrfpy.AnimationChain(\n"
            "        (frame, 'h', 110, 1.2, mcrfpy.Easing.EASE_IN_OUT),\n"
            "        (frame, 'h', 100, 1.2, mcrfpy.Easing.EASE_IN_OUT),\n"
            "        loop=True).start()\n"),
        .tp_traverse = (traverseproc)PyAnimationSequence::traverse,
        .tp_clear = (inquiry)PyAnimationSequence::clear,
        .tp_weaklistoffset = offsetof(PyAnimationSequenceObject, weakreflist),
        .tp_methods = PyAnimationSequence::methods,
        .tp_getset = PyAnimationSequence::getsetters,
        .tp_init = (initproc)PyAnimationSequence::init,
        .tp_new = PyAnimationSequence::pynew,
    };

    inline PyTypeObject PyAnimationGroupType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.AnimationGroup",
        .tp_basicsize = sizeof(PyAnimationSequenceObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)PyAnimationSequence::dealloc,
        .tp_repr = (reprfunc)PyAnimationSequence::repr,
        .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE | Py_TPFLAGS_HAVE_GC,
        .tp_doc = PyDoc_STR(
            "AnimationGroup(*steps, loop: bool = False, callback: Callable | None = None, hold: float | None = None)\n\n"
            "Runs its steps together, in the engine; it ends when every one has ended.\n\n"
            MCRF_ANIMATION_SEQUENCE_DOC_TAIL
            "Example:\n"
            "    mcrfpy.AnimationGroup(\n"
            "        (frame, 'x', 500, 1.0),\n"
            "        (frame, 'fill_color', (100, 100, 220), 1.0),\n"
            "        callback=lambda: print('done')).start()\n"),
        .tp_traverse = (traverseproc)PyAnimationSequence::traverse,
        .tp_clear = (inquiry)PyAnimationSequence::clear,
        .tp_weaklistoffset = offsetof(PyAnimationSequenceObject, weakreflist),
        .tp_methods = PyAnimationSequence::methods,
        .tp_getset = PyAnimationSequence::getsetters,
        .tp_init = (initproc)PyAnimationSequence::init,
        .tp_new = PyAnimationSequence::pynew,
    };

    inline PyTypeObject PyDelayType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.Delay",
        .tp_basicsize = sizeof(PyDelayObject),
        .tp_itemsize = 0,
        .tp_repr = (reprfunc)PyDelay::repr,
        .tp_flags = Py_TPFLAGS_DEFAULT,
        .tp_doc = PyDoc_STR(
            "Delay\n\n"
            "A step of an AnimationChain or AnimationGroup that waits. Made by "
            "mcrfpy.delay(seconds); not directly instantiable.\n\n"
            "Properties:\n"
            "    seconds (float, read-only): How long it waits.\n"),
        .tp_getset = PyDelay::getsetters,
    };
}
