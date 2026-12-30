#include "PyAnimationSequence.h"
#include "AnimationSequence.h"
#include "Animation.h"
#include "PyAnimate.h"
#include "PyWrap.h"
#include "McRFPy_API.h"
#include "McRFPy_Doc.h"
#include <algorithm>
#include <cmath>
#include <sstream>

// #797: see AnimationSequence.h for how a sequence runs.

static const char* kind_name(const AnimationSequence& seq)
{
    return seq.kind == AnimationSequence::Kind::Chain ? "AnimationChain" : "AnimationGroup";
}

static bool is_sequence(PyObject* o)
{
    return PyObject_TypeCheck(o, &mcrfpydef::PyAnimationChainType)
        || PyObject_TypeCheck(o, &mcrfpydef::PyAnimationGroupType);
}

// The engine's own animate() for the target's type: the first built-in type in its MRO that
// has one (a Python override of animate() is not a step's business).
static PyObject* engine_animate(PyObject* target)
{
    PyObject* mro = Py_TYPE(target)->tp_mro;
    if (!mro) return nullptr;
    for (Py_ssize_t i = 0; i < PyTuple_GET_SIZE(mro); i++) {
        auto* type = (PyTypeObject*)PyTuple_GET_ITEM(mro, i);
        if (type->tp_flags & Py_TPFLAGS_HEAPTYPE) continue;
        mcrf::PyRef dict(PyType_GetDict(type));
        if (!dict) continue;
        PyObject* method = nullptr;
        if (PyDict_GetItemStringRef(dict.get(), "animate", &method) < 0) return nullptr;
        if (method) return method;   // new reference
    }
    return nullptr;
}

// A (target, property, value, duration[, easing][, {"hold": seconds}]) step, built by the
// target's animate(). The trailing dict is keywords for animate(); only hold (#806) is taken.
static bool parse_animate_step(PyObject* spec, AnimationSequence::Step& out)
{
    Py_ssize_t n = PyTuple_GET_SIZE(spec);
    PyObject* kw = nullptr;
    if (n >= 1 && PyDict_Check(PyTuple_GET_ITEM(spec, n - 1))) {
        kw = PyTuple_GET_ITEM(spec, n - 1);
        PyObject *key, *value;
        Py_ssize_t pos = 0;
        while (PyDict_Next(kw, &pos, &key, &value)) {
            if (!PyUnicode_Check(key) || PyUnicode_CompareWithASCIIString(key, "hold") != 0) {
                PyErr_Format(PyExc_TypeError,
                    "an animation step's keywords take only 'hold', not %R", key);
                return false;
            }
        }
        --n;
    }
    if (n != 4 && n != 5) {
        PyErr_Format(PyExc_TypeError,
            "an animation step is (target, property, value, duration[, easing][, {'hold': seconds}]), "
            "with 4 or 5 items before the keywords, not %zd", n);
        return false;
    }
    PyObject* target = PyTuple_GET_ITEM(spec, 0);
    mcrf::PyRef method(engine_animate(target));
    if (!method) {
        if (!PyErr_Occurred())
            PyErr_Format(PyExc_TypeError,
                "an animation step's target must be something with animate() "
                "(a drawable, Entity or Entity3D), not %s", Py_TYPE(target)->tp_name);
        return false;
    }
    mcrf::PyRef positional(PyTuple_GetSlice(spec, 0, n));
    if (!positional) return false;
    mcrf::AnimationCapture capture;
    mcrf::animation_capture() = &capture;
    mcrf::PyRef result(PyObject_Call(method.get(), positional.get(), kw));   // (target, property, ...)
    mcrf::animation_capture() = nullptr;
    if (!result) return false;
    if (!capture.animation) {
        PyErr_Format(PyExc_TypeError, "%s.animate() cannot be used as an animation step",
                     Py_TYPE(target)->tp_name);
        return false;
    }
    out.type = AnimationSequence::Step::Type::Animate;
    out.anim = capture.animation;
    out.starter = std::move(capture.start);
    out.target = capture.target;
    out.property = capture.animation->getTargetProperty();
    out.duration = capture.animation->getDuration();
    out.holdSet = capture.animation->isHeld();   // #806: its own; else the sequence's
    return true;
}

// Every (target, property) a step animates, nested steps included.
static void step_keys(const AnimationSequence::Step& s, std::vector<std::pair<void*, std::string>>& out)
{
    bool dead = false;
    if (s.type == AnimationSequence::Step::Type::Animate) {
        if (auto t = s.target.lock()) out.emplace_back(t.get(), s.property);
    } else if (s.type == AnimationSequence::Step::Type::Nested) {
        s.nested->collectKeys(out, dead);
    }
}

static bool parse_step(PyObject* item, AnimationSequence::Step& out)
{
    using Type = AnimationSequence::Step::Type;
    if (is_sequence(item)) {
        out.type = Type::Nested;
        out.nested = ((PyAnimationSequenceObject*)item)->data;
        if (!out.nested) {
            PyErr_SetString(PyExc_RuntimeError, "a nested chain or group is not initialized");
            return false;
        }
        if (out.nested->parent) {
            PyErr_Format(PyExc_ValueError, "this %s is already a step of another chain or group",
                         kind_name(*out.nested));
            return false;
        }
        if (out.nested->isRunning()) {
            PyErr_Format(PyExc_ValueError, "a running %s cannot be a step: stop() it first",
                         kind_name(*out.nested));
            return false;
        }
        return true;
    }
    if (PyObject_TypeCheck(item, &mcrfpydef::PyDelayType)) {
        out.type = Type::Delay;
        out.duration = ((PyDelayObject*)item)->seconds;
        return true;
    }
    if (PyTuple_Check(item)) return parse_animate_step(item, out);
    if (PyCallable_Check(item)) {
        out.type = Type::Call;
        out.callable = PyOwned(item);
        return true;
    }
    PyErr_Format(PyExc_TypeError,
        "a step must be (target, property, value, duration[, easing]), mcrfpy.delay(seconds), "
        "a callable, or an AnimationChain or AnimationGroup, not %s", Py_TYPE(item)->tp_name);
    return false;
}

PyObject* PyAnimationSequence::pynew(PyTypeObject* type, PyObject* args, PyObject* kwds)
{
    auto* self = (PyAnimationSequenceObject*)type->tp_alloc(type, 0);
    if (self) {
        new(&self->data) std::shared_ptr<AnimationSequence>();
        self->weakreflist = nullptr;
    }
    return (PyObject*)self;
}

int PyAnimationSequence::init(PyAnimationSequenceObject* self, PyObject* args, PyObject* kwds)
{
    const bool chain = PyObject_TypeCheck((PyObject*)self, &mcrfpydef::PyAnimationChainType);
    const char* name = chain ? "AnimationChain" : "AnimationGroup";
    if (self->data) {
        PyErr_Format(PyExc_RuntimeError, "%s is already initialized", name);
        return -1;
    }

    int loop = 0;
    PyObject* callback = Py_None;
    PyObject* hold_arg = Py_None;
    if (kwds) {
        PyObject *key, *value;
        Py_ssize_t pos = 0;
        while (PyDict_Next(kwds, &pos, &key, &value)) {
            const char* k = PyUnicode_AsUTF8(key);
            if (!k) return -1;
            if (strcmp(k, "loop") == 0) {
                loop = PyObject_IsTrue(value);
                if (loop < 0) return -1;
            } else if (strcmp(k, "callback") == 0) {
                callback = value;
            } else if (strcmp(k, "hold") == 0) {
                hold_arg = value;
            } else {
                PyErr_Format(PyExc_TypeError, "%s() got an unexpected keyword argument '%s'", name, k);
                return -1;
            }
        }
    }
    if (callback != Py_None && !PyCallable_Check(callback)) {
        PyErr_SetString(PyExc_TypeError, "callback must be callable or None");
        return -1;
    }
    double hold = 0.0;   // #806
    if (!mcrf::parse_hold(hold_arg, hold)) return -1;
    const Py_ssize_t n = PyTuple_GET_SIZE(args);
    if (n == 0) {
        PyErr_Format(PyExc_ValueError, "%s needs at least one step", name);
        return -1;
    }

    auto seq = std::make_shared<AnimationSequence>(
        chain ? AnimationSequence::Kind::Chain : AnimationSequence::Kind::Group, loop != 0);
    seq->steps.resize(n);
    for (Py_ssize_t i = 0; i < n; i++) {
        mcrf::PyRef item = mcrf::hold(PyTuple_GET_ITEM(args, i));
        if (!parse_step(item.get(), seq->steps[i])) {
            // Say which step: a PEP 678 note on the error.
            PyObject* exc = PyErr_GetRaisedException();
            mcrf::PyRef note(PyUnicode_FromFormat("in %s step %zd", name, i + 1));
            if (note) {
                mcrf::PyRef r(PyObject_CallMethod(exc, "add_note", "O", note.get()));
                if (!r) PyErr_Clear();
            } else {
                PyErr_Clear();
            }
            PyErr_SetRaisedException(exc);
            return -1;
        }
    }
    // The same chain or group twice in one is refused too.
    for (Py_ssize_t i = 0; i < n; i++) {
        for (Py_ssize_t j = i + 1; j < n; j++) {
            if (seq->steps[i].nested && seq->steps[i].nested == seq->steps[j].nested) {
                PyErr_Format(PyExc_ValueError, "the same %s is steps %zd and %zd",
                             kind_name(*seq->steps[i].nested), i + 1, j + 1);
                return -1;
            }
        }
    }
    // A group runs its steps together: two of them animating the same (target, property),
    // nested chains included, would cancel each other (#800). Refused, even when a nested
    // chain's steps would not overlap in time (a chain's own steps take turns).
    if (!chain) {
        std::vector<std::vector<std::pair<void*, std::string>>> keys(n);
        for (Py_ssize_t i = 0; i < n; i++) step_keys(seq->steps[i], keys[i]);
        for (Py_ssize_t i = 0; i < n; i++) {
            for (Py_ssize_t j = i + 1; j < n; j++) {
                for (const auto& k : keys[i]) {
                    if (std::find(keys[j].begin(), keys[j].end(), k) != keys[j].end()) {
                        PyErr_Format(PyExc_ValueError,
                            "steps %zd and %zd of this AnimationGroup both animate '%s' of the same "
                            "target: the steps of a group run at the same time, so they would "
                            "cancel each other", i + 1, j + 1, k.second.c_str());
                        return -1;
                    }
                }
            }
        }
    }
    if (hold > 0.0) seq->applyHold(hold);   // #806: steps without their own hold take it
    seq->finalize();
    if (seq->loop && !(seq->cycleDuration() > 0.0)) {
        PyErr_Format(PyExc_ValueError,
            "a looping %s needs steps that take time (one pass takes 0 seconds)", name);
        return -1;
    }
    for (auto& s : seq->steps)
        if (s.nested) s.nested->parent = seq.get();
    if (callback != Py_None) seq->callback = PyOwned(callback);

    self->data = seq;
    if (mcrf::register_wrapper(self->data->serial_number, (PyObject*)self) < 0) return -1;
    return 0;
}

PyObject* PyAnimationSequence::pyobject_for(const std::shared_ptr<AnimationSequence>& seq)
{
    if (!seq) Py_RETURN_NONE;
    PyTypeObject* type = seq->kind == AnimationSequence::Kind::Chain
        ? &mcrfpydef::PyAnimationChainType : &mcrfpydef::PyAnimationGroupType;
    return mcrf::cached_wrapper<PyAnimationSequenceObject>(seq->serial_number, type,
        [&](PyAnimationSequenceObject* obj) {
            new(&obj->data) std::shared_ptr<AnimationSequence>(seq);
            obj->weakreflist = nullptr;
        });
}

// #468 / #441: while the engine holds the sequence (running) it is not the wrapper's alone,
// and nothing is reported; otherwise its callables and callback are.
int PyAnimationSequence::traverse(PyAnimationSequenceObject* self, visitproc visit, void* arg)
{
    if (!self->data || !mcrf::owns_exclusively(self->data.use_count(), 0)) return 0;
    return self->data->visitPython(visit, arg);
}

int PyAnimationSequence::clear(PyAnimationSequenceObject* self)
{
    if (!self->data || !mcrf::owns_exclusively(self->data.use_count(), 0)) return 0;
    self->data->clearPython();
    return 0;
}

void PyAnimationSequence::dealloc(PyAnimationSequenceObject* self)
{
    PyObject_GC_UnTrack((PyObject*)self);
    if (self->weakreflist) PyObject_ClearWeakRefs((PyObject*)self);
    // A running sequence lives on: the engine holds it (and pins this wrapper, so a
    // running one never gets here).
    self->data.~shared_ptr();
    Py_TYPE(self)->tp_free((PyObject*)self);
}

PyObject* PyAnimationSequence::repr(PyAnimationSequenceObject* self)
{
    if (!self->data) return PyUnicode_FromFormat("<%s (uninitialized)>", Py_TYPE(self)->tp_name);
    std::ostringstream os;
    os << "<" << kind_name(*self->data) << " steps=" << self->data->steps.size()
       << " duration=" << self->data->cycleDuration() << "s";
    if (self->data->loop) os << " loop";
    os << (self->data->isActive() ? " running>" : ">");
    return PyUnicode_FromString(os.str().c_str());
}

static bool ready(PyAnimationSequenceObject* self, const char* what)
{
    if (!self->data) {
        PyErr_Format(PyExc_RuntimeError, "%s is not initialized", Py_TYPE(self)->tp_name);
        return false;
    }
    if (self->data->parent) {
        PyErr_Format(PyExc_RuntimeError,
            "this %s is a step of another chain or group: %s the outermost one",
            kind_name(*self->data), what);
        return false;
    }
    return true;
}

PyObject* PyAnimationSequence::start(PyAnimationSequenceObject* self, PyObject* Py_UNUSED(ignored))
{
    if (!ready(self, "start()")) return nullptr;
    if (McRFPy_API::propagatePendingExit()) return nullptr;   // #557
    if (self->data->inRun()) {
        PyErr_Format(PyExc_RuntimeError,
            "cannot start() this %s from inside its own run (a step of it is running): "
            "stop() it, or start it again from its callback", kind_name(*self->data));
        return nullptr;
    }
    std::shared_ptr<AnimationSequence> keep = self->data;
    if (!keep->start()) return nullptr;
    return Py_NewRef((PyObject*)self);
}

PyObject* PyAnimationSequence::stop(PyAnimationSequenceObject* self, PyObject* Py_UNUSED(ignored))
{
    if (!ready(self, "stop()")) return nullptr;
    std::shared_ptr<AnimationSequence> keep = self->data;
    keep->stop();
    Py_RETURN_NONE;
}

PyObject* PyAnimationSequence::complete(PyAnimationSequenceObject* self, PyObject* Py_UNUSED(ignored))
{
    if (!ready(self, "complete()")) return nullptr;
    if (McRFPy_API::propagatePendingExit()) return nullptr;   // #557
    if (self->data->inRun()) {
        PyErr_Format(PyExc_RuntimeError,
            "cannot complete() this %s from inside its own run (a step of it is running): "
            "stop() it instead", kind_name(*self->data));
        return nullptr;
    }
    std::shared_ptr<AnimationSequence> keep = self->data;
    if (!keep->complete()) return nullptr;
    Py_RETURN_NONE;
}

PyObject* PyAnimationSequence::get_running(PyAnimationSequenceObject* self, void*)
{
    return PyBool_FromLong(self->data && self->data->isActive());
}

PyObject* PyAnimationSequence::get_loop(PyAnimationSequenceObject* self, void*)
{
    return PyBool_FromLong(self->data && self->data->loop);
}

PyObject* PyAnimationSequence::get_duration(PyAnimationSequenceObject* self, void*)
{
    return PyFloat_FromDouble(self->data ? self->data->cycleDuration() : 0.0);
}

PyObject* PyAnimationSequence::get_hold(PyAnimationSequenceObject* self, void*)
{
    if (!self->data || !self->data->holdSet) Py_RETURN_NONE;
    return PyFloat_FromDouble(self->data->hold);
}

PyObject* PyAnimationSequence::delay(PyObject*, PyObject* arg)
{
    double seconds = PyFloat_AsDouble(arg);
    if (seconds == -1.0 && PyErr_Occurred()) return nullptr;
    if (!mcrf::require_finite(seconds, "seconds")) return nullptr;
    if (seconds < 0.0) {
        mcrf::raise_got(PyExc_ValueError, "seconds must not be negative", seconds);
        return nullptr;
    }
    auto* d = PyObject_New(PyDelayObject, &mcrfpydef::PyDelayType);
    if (!d) return nullptr;
    d->seconds = seconds;
    return (PyObject*)d;
}

PyObject* PyAnimationSequence::running_sequences()
{
    auto seqs = AnimationManager::getInstance().runningSequences();
    mcrf::PyRef tuple(PyTuple_New((Py_ssize_t)seqs.size()));
    if (!tuple) return nullptr;
    for (size_t i = 0; i < seqs.size(); i++) {
        PyObject* w = pyobject_for(seqs[i]);
        if (!w) return nullptr;
        PyTuple_SET_ITEM(tuple.get(), (Py_ssize_t)i, w);
    }
    return tuple.release();
}

PyMethodDef PyAnimationSequence::methods[] = {
    {"start", (PyCFunction)start, METH_NOARGS,
     MCRF_METHOD(AnimationChain, start,
         MCRF_SIG("()", "AnimationChain | AnimationGroup"),
         MCRF_DESC("Start from the first step (again, if it is running: the old run ends with no "
                   "callback). Each step claims its (target, property) only while it runs. Steps that "
                   "take no time run now.")
         MCRF_RETURNS("self, so `AnimationChain(...).start()` keeps a reference if you want one")
         MCRF_RAISES("RuntimeError", "it is a step of another chain or group, a step's target no longer exists, or it is called from inside its own run (one of its steps); start it again from its callback instead")
         MCRF_NOTE("An exception raised by a callable step run now propagates, and the run is stopped.")
     )},
    {"stop", (PyCFunction)stop, METH_NOARGS,
     MCRF_METHOD(AnimationChain, stop,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Stop where it is: no further steps, no callback, its claims released. "
                   "Properties keep the values they have.")
         MCRF_RAISES("RuntimeError", "it is a step of another chain or group")
     )},
    {"complete", (PyCFunction)complete, METH_NOARGS,
     MCRF_METHOD(AnimationChain, complete,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Run the rest of this pass at once, in order: animations jump to their end "
                   "values, callables are called; a loop ends. Then the callback is called. "
                   "Does nothing if it is not running.")
         MCRF_RAISES("RuntimeError", "it is a step of another chain or group, or it is called from inside its own run (one of its steps)")
     )},
    {NULL}
};

PyGetSetDef PyAnimationSequence::getsetters[] = {
    {"running", (getter)get_running, NULL,
     MCRF_PROPERTY(running, "Started and not yet ended or stopped (bool, read-only). For a nested "
                            "chain or group: its part of the outermost one is running now."), NULL},
    {"loop", (getter)get_loop, NULL,
     MCRF_PROPERTY(loop, "Whether it starts over from the first step when the last ends (bool, read-only)."), NULL},
    {"hold", (getter)get_hold, NULL,
     MCRF_PROPERTY(hold, "Pose rate (float | None, read-only): the hold= given to its steps that set none, "
                         "its own or the one it inherited as a step of a chain or group; None if neither."), NULL},
    {"duration", (getter)get_duration, NULL,
     MCRF_PROPERTY(duration, "Seconds one pass takes: a chain's steps added up, a group's longest (float, read-only)."), NULL},
    {NULL}
};

PyObject* PyDelay::repr(PyDelayObject* self)
{
    std::ostringstream os;
    os << "<Delay " << self->seconds << "s>";
    return PyUnicode_FromString(os.str().c_str());
}

PyObject* PyDelay::get_seconds(PyDelayObject* self, void*)
{
    return PyFloat_FromDouble(self->seconds);
}

PyGetSetDef PyDelay::getsetters[] = {
    {"seconds", (getter)get_seconds, NULL,
     MCRF_PROPERTY(seconds, "How long the step waits, in seconds (float, read-only)."), NULL},
    {NULL}
};
