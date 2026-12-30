#include "PyAnimation.h"
#include "PyWrap.h"
#include "McRFPy_API.h"
#include "McRFPy_Doc.h"
#include "PyEasing.h"
#include "UIDrawable.h"
#include "UIFrame.h"
#include "UICaption.h"
#include "UISprite.h"
#include "PyGridData.h"
#include "UIEntity.h"
#include "UI.h"  // For the PyTypeObject definitions
#include <cstring>  // For strcmp in parseConflictMode

PyObject* PyAnimation::create(PyTypeObject* type, PyObject* args, PyObject* kwds) {
    PyAnimationObject* self = (PyAnimationObject*)type->tp_alloc(type, 0);
    if (self != NULL) {
        // Will be initialized in init
    }
    return (PyObject*)self;
}

int PyAnimation::init(PyAnimationObject* self, PyObject* args, PyObject* kwds) {
    static const char* keywords[] = {"property", "target", "duration", "easing", "delta", "loop", "callback", nullptr};

    const char* property_name;
    PyObject* target_value;
    float duration;
    double duration_d = 0.0;
    PyObject* easing_arg = Py_None;
    int delta = 0;
    int loop_val = 0;
    PyObject* callback = nullptr;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "sOd|OppO", const_cast<char**>(keywords),
                                      &property_name, &target_value, &duration_d, &easing_arg, &delta, &loop_val, &callback)) {
        return -1;
    }
    // A duration is a finite, non-negative number of seconds: nan jumps to the end and inf never
    // progresses (#540 item 12); a negative one has no meaning.
    if (!mcrf::require_finite(duration_d, "duration")) return -1;
    if (duration_d < 0.0) {
        mcrf::raise_got(PyExc_ValueError, "duration must not be negative", duration_d);
        return -1;
    }
    duration = static_cast<float>(duration_d);
    
    // Validate callback is callable if provided
    if (callback && callback != Py_None && !PyCallable_Check(callback)) {
        PyErr_SetString(PyExc_TypeError, "callback must be callable");
        return -1;
    }
    
    // Convert None to nullptr for C++
    if (callback == Py_None) {
        callback = nullptr;
    }
    
    // Convert Python target value to AnimationValue
    AnimationValue animValue;
    
    if (PyFloat_Check(target_value)) {
        float f;
        if (!mcrf::to_float(target_value, f, "target_value")) return -1;  // #540 item 12
        animValue = f;
    }
    else if (PyLong_Check(target_value)) {
        animValue = static_cast<int>(PyLong_AsLong(target_value));
    }
    else if (PyList_Check(target_value)) {
        // List of integers for sprite animation
        std::vector<int> indices;
        Py_ssize_t size = PyList_Size(target_value);
        for (Py_ssize_t i = 0; i < size; i++) {
            PyObject* item = PyList_GetItem(target_value, i);
            if (PyLong_Check(item)) {
                indices.push_back(PyLong_AsLong(item));
            } else {
                PyErr_SetString(PyExc_TypeError, "Sprite animation list must contain only integers");
                return -1;
            }
        }
        animValue = indices;
    }
    else if (PyTuple_Check(target_value)) {
        Py_ssize_t size = PyTuple_Size(target_value);
        if (size == 2) {
            // Vector2f
            float x, y;
            if (!mcrf::to_float(PyTuple_GetItem(target_value, 0), x, "target_value[0]") ||
                !mcrf::to_float(PyTuple_GetItem(target_value, 1), y, "target_value[1]")) return -1;  // #540 item 12
            animValue = mcrf::Vector2f(x, y);
        }
        else if (size == 3 || size == 4) {
            // Color (RGB or RGBA)
            int r = PyLong_AsLong(PyTuple_GetItem(target_value, 0));
            int g = PyLong_AsLong(PyTuple_GetItem(target_value, 1));
            int b = PyLong_AsLong(PyTuple_GetItem(target_value, 2));
            int a = size == 4 ? PyLong_AsLong(PyTuple_GetItem(target_value, 3)) : 255;
            animValue = mcrf::Color(r, g, b, a);
        }
        else {
            PyErr_SetString(PyExc_ValueError, "Tuple must have 2 elements (vector) or 3-4 elements (color)");
            return -1;
        }
    }
    else if (PyUnicode_Check(target_value)) {
        // String for text animation
        const char* str = PyUnicode_AsUTF8(target_value);
        animValue = std::string(str);
    }
    else {
        PyErr_SetString(PyExc_TypeError, "Target value must be float, int, list, tuple, or string");
        return -1;
    }

    // Get easing function from argument (enum, string, int, or None)
    EasingFunction easingFunc;
    if (!PyEasing::from_arg(easing_arg, &easingFunc, nullptr)) {
        return -1;  // Error already set by from_arg
    }

    // Create the Animation
    self->data = std::make_shared<Animation>(property_name, animValue, duration, easingFunc, delta != 0, loop_val != 0, callback);

    return 0;
}

// #468: an animation held only by its wrapper (finished, or no longer in the
// AnimationManager) reports its callback, so a cycle through it (a callback that
// reaches the wrapper, e.g. through its module's globals) is collectable.
int PyAnimation::traverse(PyAnimationObject* self, visitproc visit, void* arg) {
    if (!self->data || !mcrf::owns_exclusively(self->data.use_count(), 0)) return 0;
    return self->data->visitCallback(visit, arg);
}

int PyAnimation::clear(PyAnimationObject* self) {
    if (!self->data || !mcrf::owns_exclusively(self->data.use_count(), 0)) return 0;
    self->data->clearCallback();
    return 0;
}

void PyAnimation::dealloc(PyAnimationObject* self) {
    PyObject_GC_UnTrack((PyObject*)self);
    self->data.reset();
    Py_TYPE(self)->tp_free((PyObject*)self);
}

PyObject* PyAnimation::repr(PyAnimationObject* self) {
    if (!self->data) {
        return PyUnicode_FromString("<Animation (uninitialized)>");
    }

    std::string property = self->data->getTargetProperty();
    float duration = self->data->getDuration();
    float elapsed = self->data->getElapsed();
    bool complete = self->data->isComplete();
    bool delta = self->data->isDelta();
    bool hasTarget = self->data->hasValidTarget();

    // Format: <Animation 'property' duration=2.0s elapsed=0.5s running>
    // or:     <Animation 'property' duration=2.0s complete>
    // or:     <Animation 'property' duration=2.0s delta complete>
    // or:     <Animation 'property' duration=2.0s (no target)>

    std::string status;
    if (!hasTarget) {
        status = "(no target)";
    } else if (complete) {
        status = "complete";
    } else {
        char buf[32];
        snprintf(buf, sizeof(buf), "elapsed=%.2fs", elapsed);
        status = buf;
    }

    char result[256];
    if (delta) {
        snprintf(result, sizeof(result),
                 "<Animation '%s' duration=%.2fs delta %s>",
                 property.c_str(), duration, status.c_str());
    } else {
        snprintf(result, sizeof(result),
                 "<Animation '%s' duration=%.2fs %s>",
                 property.c_str(), duration, status.c_str());
    }

    return PyUnicode_FromString(result);
}

// #840: an Animation made without __init__ has nothing to read or run.
static bool ready(const PyAnimationObject* self) {
    if (self->data) return true;
    PyErr_SetString(PyExc_RuntimeError, "Animation is not initialized");
    return false;
}

PyObject* PyAnimation::get_property(PyAnimationObject* self, void* closure) {
    if (!ready(self)) return NULL;
    return PyUnicode_FromString(self->data->getTargetProperty().c_str());
}

PyObject* PyAnimation::get_duration(PyAnimationObject* self, void* closure) {
    if (!ready(self)) return NULL;
    return PyFloat_FromDouble(self->data->getDuration());
}

PyObject* PyAnimation::get_elapsed(PyAnimationObject* self, void* closure) {
    if (!ready(self)) return NULL;
    return PyFloat_FromDouble(self->data->getElapsed());
}

PyObject* PyAnimation::get_is_complete(PyAnimationObject* self, void* closure) {
    if (!ready(self)) return NULL;
    return PyBool_FromLong(self->data->isComplete());
}

PyObject* PyAnimation::get_is_delta(PyAnimationObject* self, void* closure) {
    if (!ready(self)) return NULL;
    return PyBool_FromLong(self->data->isDelta());
}

PyObject* PyAnimation::get_is_looping(PyAnimationObject* self, void* closure) {
    if (!ready(self)) return NULL;
    return PyBool_FromLong(self->data->isLooping());
}

PyObject* PyAnimation::get_hold(PyAnimationObject* self, void* closure) {
    if (!ready(self)) return NULL;
    if (!self->data->isHeld()) Py_RETURN_NONE;
    return PyFloat_FromDouble(self->data->getHold());
}

// Helper to convert Python string to AnimationConflictMode
static bool parseConflictMode(const char* mode_str, AnimationConflictMode& mode) {
    if (!mode_str || strcmp(mode_str, "replace") == 0) {
        mode = AnimationConflictMode::REPLACE;
    } else if (strcmp(mode_str, "queue") == 0) {
        mode = AnimationConflictMode::QUEUE;
    } else if (strcmp(mode_str, "error") == 0) {
        mode = AnimationConflictMode::RAISE_ERROR;
    } else {
        PyErr_Format(PyExc_ValueError,
            "Invalid conflict_mode '%s'. Must be 'replace', 'queue', or 'error'.", mode_str);
        return false;
    }
    return true;
}

PyObject* PyAnimation::start(PyAnimationObject* self, PyObject* args, PyObject* kwds) {
    if (!ready(self)) return NULL;
    static const char* kwlist[] = {"target", "conflict_mode", nullptr};
    PyObject* target_obj;
    const char* conflict_mode_str = nullptr;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O|s", const_cast<char**>(kwlist),
                                      &target_obj, &conflict_mode_str)) {
        return NULL;
    }

    // Parse conflict mode
    AnimationConflictMode conflict_mode;
    if (!parseConflictMode(conflict_mode_str, conflict_mode)) {
        return NULL;  // Error already set
    }

    // Use direct type references (no ref counting needed for static types)
    bool handled = false;

    // Use PyObject_IsInstance to support inheritance
    if (PyObject_TypeCheck(target_obj, &mcrfpydef::PyUIFrameType)) {
        PyUIFrameObject* frame = (PyUIFrameObject*)target_obj;
        if (frame->data) {
            self->data->start(frame->data);
            AnimationManager::getInstance().addAnimation(self->data, conflict_mode);
            handled = true;
        }
    }
    else if (PyObject_TypeCheck(target_obj, &mcrfpydef::PyUICaptionType)) {
        PyUICaptionObject* caption = (PyUICaptionObject*)target_obj;
        if (caption->data) {
            self->data->start(caption->data);
            AnimationManager::getInstance().addAnimation(self->data, conflict_mode);
            handled = true;
        }
    }
    else if (PyObject_TypeCheck(target_obj, &mcrfpydef::PyUISpriteType)) {
        PyUISpriteObject* sprite = (PyUISpriteObject*)target_obj;
        if (sprite->data) {
            self->data->start(sprite->data);
            AnimationManager::getInstance().addAnimation(self->data, conflict_mode);
            handled = true;
        }
    }
    else if (PyObject_TypeCheck(target_obj, &mcrfpydef::PyUIGridViewType)) {
        // #252: GridView (unified Grid) - animate the view directly
        PyUIGridViewObject* view = (PyUIGridViewObject*)target_obj;
        if (view->data) {
            self->data->start(view->data);
            AnimationManager::getInstance().addAnimation(self->data, conflict_mode);
            handled = true;
        }
    }
    // #361: a GridData is NOT an animation target -- it has no position, size,
    // color or camera to tween. Animate the Grid (GridView) that displays it.
    else if (PyObject_TypeCheck(target_obj, &mcrfpydef::PyUIEntityType)) {
        // Special handling for Entity since it doesn't inherit from UIDrawable
        PyUIEntityObject* entity = (PyUIEntityObject*)target_obj;
        if (entity->data) {
            self->data->startEntity(entity->data);
            AnimationManager::getInstance().addAnimation(self->data, conflict_mode);
            handled = true;
        }
    }

    if (!handled) {
        PyErr_SetString(PyExc_TypeError, "Target must be a Frame, Caption, Sprite, Grid, or Entity (or a subclass of these)");
        return NULL;
    }

    // Check if an error was set (e.g., from ERROR conflict mode)
    if (PyErr_Occurred()) {
        return NULL;
    }

    Py_RETURN_NONE;
}

PyObject* PyAnimation::update(PyAnimationObject* self, PyObject* args) {
    if (!ready(self)) return NULL;
    float deltaTime;
    if (!PyArg_ParseTuple(args, "f", &deltaTime)) {
        return NULL;
    }
    
    // #806: a held animation samples the engine's animation clock, which update() does not move.
    if (self->data->isHeld()) {
        PyErr_SetString(PyExc_RuntimeError,
            "update() cannot drive a held animation (hold=): it samples the engine's animation "
            "clock, which only frames (mcrfpy.step(), the game loop) advance");
        return NULL;
    }
    bool still_running = self->data->update(deltaTime);
    return PyBool_FromLong(still_running);
}

PyObject* PyAnimation::get_current_value(PyAnimationObject* self, PyObject* args) {
    if (!ready(self)) return NULL;
    AnimationValue value = self->data->getCurrentValue();
    
    // Convert AnimationValue back to Python
    return std::visit([](const auto& val) -> PyObject* {
        using T = std::decay_t<decltype(val)>;
        
        if constexpr (std::is_same_v<T, float>) {
            return PyFloat_FromDouble(val);
        }
        else if constexpr (std::is_same_v<T, int>) {
            return PyLong_FromLong(val);
        }
        else if constexpr (std::is_same_v<T, std::vector<int>>) {
            // This shouldn't happen as we interpolate to int
            return PyLong_FromLong(0);
        }
        else if constexpr (std::is_same_v<T, mcrf::Color>) {
            return Py_BuildValue("(iiii)", val.r, val.g, val.b, val.a);
        }
        else if constexpr (std::is_same_v<T, mcrf::Vector2f>) {
            return Py_BuildValue("(ff)", val.x, val.y);
        }
        else if constexpr (std::is_same_v<T, std::string>) {
            return PyUnicode_FromString(val.c_str());
        }
        else if constexpr (std::is_same_v<T, AnimQuat>) {  // #791
            return Py_BuildValue("(ffff)", val.x, val.y, val.z, val.w);
        }
        else if constexpr (std::is_same_v<T, AnimVec3>) {
            return Py_BuildValue("(fff)", val.x, val.y, val.z);
        }

        Py_RETURN_NONE;
    }, value);
}

PyObject* PyAnimation::complete(PyAnimationObject* self, PyObject* args) {
    if (!ready(self)) return NULL;
    self->data->complete();
    Py_RETURN_NONE;
}

PyObject* PyAnimation::stop(PyAnimationObject* self, PyObject* args) {
    if (!ready(self)) return NULL;
    self->data->stop();
    Py_RETURN_NONE;
}

PyObject* PyAnimation::has_valid_target(PyAnimationObject* self, PyObject* args) {
    if (!ready(self)) return NULL;
    if (self->data->hasValidTarget()) {
        Py_RETURN_TRUE;
    }
    Py_RETURN_FALSE;
}

PyGetSetDef PyAnimation::getsetters[] = {
    {"property", (getter)get_property, NULL,
     MCRF_PROPERTY(property, "Target property name (str, read-only). The property being animated (e.g., 'pos', 'opacity', 'sprite_index')."), NULL},
    {"duration", (getter)get_duration, NULL,
     MCRF_PROPERTY(duration, "Animation duration in seconds (float, read-only). Total time for the animation to complete."), NULL},
    {"elapsed", (getter)get_elapsed, NULL,
     MCRF_PROPERTY(elapsed, "Elapsed time in seconds (float, read-only). Time since the animation started."), NULL},
    {"is_complete", (getter)get_is_complete, NULL,
     MCRF_PROPERTY(is_complete, "Whether animation is complete (bool, read-only). True when elapsed >= duration or complete() was called; False while it waits in a queue."), NULL},
    {"is_delta", (getter)get_is_delta, NULL,
     MCRF_PROPERTY(is_delta, "Whether animation uses delta mode (bool, read-only). In delta mode, the target value is added to the starting value."), NULL},
    {"is_looping", (getter)get_is_looping, NULL,
     MCRF_PROPERTY(is_looping, "Whether animation loops (bool, read-only). Looping animations repeat from the start when they reach the end."), NULL},
    {"hold", (getter)get_hold, NULL,
     MCRF_PROPERTY(hold, "Pose rate (float | None, read-only): the seconds each sampled value is held (animate()'s hold=), "
                         "or None for a continuous animation."), NULL},
    {NULL}
};

PyMethodDef PyAnimation::methods[] = {
    {"start", (PyCFunction)start, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Animation, start,
         MCRF_SIG("(target: UIDrawable, conflict_mode: str = 'replace')", "None"),
         MCRF_DESC("Start the animation on a target UI element."),
         MCRF_ARGS_START
         MCRF_ARG("target", "The UI element to animate (Frame, Caption, Sprite, Grid, or Entity)")
         MCRF_ARG("conflict_mode", "How to handle conflicts if property is already animating: "
                  "'replace' (default) - complete existing animation and start new one; "
                  "'queue' - wait for existing animation, and any queued before this one, to complete (behind a looping one: never, until it "
                  "is stopped); behind an AnimationChain/AnimationGroup step, wait only for that step "
                  "and take the property when it ends, ahead of a step beginning on it in that same "
                  "instant (that step is cancelled; its time still runs out); "
                  "'error' - raise RuntimeError if property is busy")
         MCRF_RETURNS("None")
         MCRF_RAISES("RuntimeError", "When conflict_mode='error' and property is already animating")
         MCRF_NOTE("The animation will automatically stop if the target is destroyed.")
     )},
    {"update", (PyCFunction)update, METH_VARARGS,
     MCRF_METHOD(Animation, update,
         MCRF_SIG("(delta_time: float)", "bool"),
         MCRF_DESC("Update the animation by the given time delta."),
         MCRF_ARGS_START
         MCRF_ARG("delta_time", "Time elapsed since last update in seconds")
         MCRF_RETURNS("bool: True if animation is still running, False if complete")
         MCRF_RAISES("RuntimeError", "The animation has a hold (pose rate): only frames advance it")
         MCRF_NOTE("Typically called by AnimationManager automatically. Manual calls only needed for custom animation control.")
     )},
    {"get_current_value", (PyCFunction)get_current_value, METH_NOARGS,
     MCRF_METHOD(Animation, get_current_value,
         MCRF_SIG("()", "Any"),
         MCRF_DESC("Get the current interpolated value of the animation."),
         MCRF_RETURNS("Any: Current value (type depends on property: float, int, Color tuple, Vector tuple, or str)")
         MCRF_NOTE("Return type matches the target property type. For sprite_index returns int, for pos returns (x, y), for fill_color returns (r, g, b, a).")
     )},
    {"complete", (PyCFunction)complete, METH_NOARGS,
     MCRF_METHOD(Animation, complete,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Complete the animation immediately by jumping to the final value."),
         MCRF_RETURNS("None")
         MCRF_NOTE("Sets elapsed = duration and applies target value immediately. Completion callback will be called if set.")
     )},
    {"stop", (PyCFunction)stop, METH_NOARGS,
     MCRF_METHOD(Animation, stop,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Stop the animation without completing it."),
         MCRF_RETURNS("None")
         MCRF_NOTE("Unlike complete(), this does NOT apply the final value and does NOT trigger the callback. "
                   "The animation is simply cancelled and will be removed from the AnimationManager.")
     )},
    {"hasValidTarget", (PyCFunction)has_valid_target, METH_NOARGS,
     MCRF_METHOD(Animation, hasValidTarget,
         MCRF_SIG("()", "bool"),
         MCRF_DESC("Check if the animation still has a valid target."),
         MCRF_RETURNS("bool: True if the target still exists, False if it was destroyed")
         MCRF_NOTE("Animations automatically clean up when targets are destroyed. Use this to check if manual cleanup is needed.")
     )},
    {NULL}
};