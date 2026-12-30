#include "Display.h"
#include "InputDocs.h"
#include "PySceneObject.h"
#include "PyScene.h"
#include "GameEngine.h"
#include "McRFPy_API.h"
#include "McRFPy_Doc.h"
#include "PyTransition.h"
#include "PyKey.h"
#include "PyInputState.h"
#include "PyVector.h"
#include "PyWrap.h"
#include "UIDrawable.h"
#include "UICollection.h"  // #464: Scene.children
#include "InputRouter.h"    // #730: key_args, input_result
#include <iostream>
#include <unordered_map>

// Static map to store Python scene objects by name
static std::map<std::string, PySceneObject*> python_scenes;

// #464: every live Scene wrapper by its C++ scene (borrowed; erased in dealloc), so a
// drawable's parent scene finds its Python object whether or not it holds a name.
static std::unordered_map<const Scene*, PySceneObject*> live_scene_wrappers;

PyObject* PySceneClass::wrapper_for(const Scene* scene)
{
    auto it = live_scene_wrappers.find(scene);
    if (it == live_scene_wrappers.end()) return nullptr;
    Py_INCREF(it->second);
    return (PyObject*)it->second;
}

// #464: `self` takes `name` from whatever scene holds it. The old scene is unregistered
// and keeps its children and handlers (register() it again to bring it back). If it was
// the scene being shown, the new one is shown instead: the old one gets on_exit, the new
// one on_enter, as if activated without a transition. Call after self->scene exists.
static void take_scene_name(PySceneObject* self, const std::string& name, GameEngine* game)
{
    // #732 S5a: the window showing the name, by id (unregisterScene moves it to another scene)
    const mcrf::EngineWindow* shown = game->windowShowing(name);
    const bool was_current = shown != nullptr;
    const mcrf::WindowId shown_id = shown ? shown->id : 0;
    PySceneObject* old_scene = nullptr;
    auto it = python_scenes.find(name);
    if (it != python_scenes.end() && it->second != self) {
        old_scene = it->second;  // the registry's reference, released below
        python_scenes.erase(it);
    }
    if (was_current && old_scene) PySceneClass::call_on_exit(old_scene);
    game->unregisterScene(name);
    game->registerScene(name, self->scene);
    if (python_scenes.count(name) == 0) {
        python_scenes[name] = self;
        Py_INCREF(self);  // python_scenes holds a reference
    }
    if (was_current) {
        game->window(shown_id).scene = name;
        if (old_scene && !McRFPy_API::exitPending()) PySceneClass::call_on_enter(self);
    }
    Py_XDECREF(old_scene);
}

void PySceneClass::release_registry()
{
    // Moved out first: a wrapper's dealloc erases itself from python_scenes.
    std::map<std::string, PySceneObject*> doomed;
    doomed.swap(python_scenes);
    for (auto& [name, wrapper] : doomed) Py_DECREF(wrapper);
}

PyObject* PySceneClass::__new__(PyTypeObject* type, PyObject* args, PyObject* kwds)
{
    PySceneObject* self = (PySceneObject*)type->tp_alloc(type, 0);
    if (self) {
        // tp_alloc zero-fills; construct the C++ members (__dealloc destroys them).
        new (&self->name) std::string();
        new (&self->scene) std::shared_ptr<PyScene>();
        self->initialized = false;
        // Don't create C++ scene yet - wait for __init__
    }
    return (PyObject*)self;
}

int PySceneClass::__init__(PySceneObject* self, PyObject* args, PyObject* kwds)
{
    if (McRFPy_API::propagatePendingExit()) return -1;  // #557: nothing after an exit request
    static const char* keywords[] = {"name", nullptr};
    const char* name = nullptr;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "s", const_cast<char**>(keywords), &name)) {
        return -1;
    }

    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
        return -1;
    }

    self->name = name;

    // Create the C++ PyScene with shared ownership
    if (self->scene) live_scene_wrappers.erase(self->scene.get());  // __init__ re-run
    self->scene = std::make_shared<PyScene>(game);
    live_scene_wrappers[self->scene.get()] = self;

    // Register with the game engine and our registry, taking the name from any
    // scene that has it (#464)
    take_scene_name(self, self->name, game);

    self->initialized = true;

    // The re-registration may have run on_exit/on_enter, one of which asked to exit (#557)
    if (McRFPy_API::propagatePendingExit()) return -1;

    return 0;
}

void PySceneClass::__dealloc(PyObject* self_obj)
{
    PySceneObject* self = (PySceneObject*)self_obj;
    PyObject_GC_UnTrack(self_obj);

    // Remove from python_scenes registry if we're the registered scene
    if (python_scenes.count(self->name) > 0 && python_scenes[self->name] == self) {
        python_scenes.erase(self->name);
    }

    if (self->scene) {
        auto it = live_scene_wrappers.find(self->scene.get());
        if (it != live_scene_wrappers.end() && it->second == self) live_scene_wrappers.erase(it);
    }

    // Release our shared_ptr reference to the C++ scene
    // If GameEngine still holds a reference, the scene survives
    // If not, this may be the last reference and the scene is deleted
    self->scene.~shared_ptr();
    self->name.~basic_string();  // #464: leaked one name buffer per Scene object

    // Call Python object destructor
    Py_TYPE(self)->tp_free(self);
}

// #441: a registered scene is reachable anyway (python_scenes holds this wrapper while
// the engine holds the scene), so only an unregistered one -- owned by this wrapper
// alone -- reports its key handler and what its children own.
int PySceneClass::traverse(PyObject* self_obj, visitproc visit, void* arg)
{
    PySceneObject* self = (PySceneObject*)self_obj;
    if (!self->scene || !mcrf::owns_exclusively(self->scene.use_count(), 0)) return 0;
    MCRF_VISIT(mcrf::visit_callable(self->scene->key_callable, visit, arg));
    MCRF_VISIT(mcrf::visit_callable(self->scene->text_callable, visit, arg));
    return UIDrawable::traverseChildren(self->scene->ui_elements, nullptr, self->scene.get(), visit, arg);
}

int PySceneClass::clear(PyObject* self_obj)
{
    PySceneObject* self = (PySceneObject*)self_obj;
    if (!self->scene || !mcrf::owns_exclusively(self->scene.use_count(), 0)) return 0;
    self->scene->key_callable.reset();
    self->scene->text_callable.reset();
    UIDrawable::clearChildren(self->scene->ui_elements, nullptr, self->scene.get());
    return 0;
}

PyObject* PySceneClass::__repr__(PySceneObject* self)
{
    return PyUnicode_FromFormat("<Scene '%s'>", self->name.c_str());
}

PyObject* PySceneClass::activate(PySceneObject* self, PyObject* args, PyObject* kwds)
{
    static const char* keywords[] = {"transition", "duration", nullptr};
    PyObject* transition_arg = nullptr;
    PyObject* duration_arg = nullptr;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OO", const_cast<char**>(keywords),
                                      &transition_arg, &duration_arg)) {
        return NULL;
    }

    // Get transition type (use default if not provided)
    TransitionType transition_type;
    bool trans_was_none = false;
    if (transition_arg) {
        if (!PyTransition::from_arg(transition_arg, &transition_type, &trans_was_none)) {
            return NULL;
        }
    } else {
        transition_type = PyTransition::default_transition;
    }

    // Get duration (use default if not provided)
    float duration;
    if (duration_arg && duration_arg != Py_None) {
        if (PyFloat_Check(duration_arg)) {
            duration = static_cast<float>(PyFloat_AsDouble(duration_arg));
        } else if (PyLong_Check(duration_arg)) {
            duration = static_cast<float>(PyLong_AsLong(duration_arg));
        } else {
            PyErr_SetString(PyExc_TypeError, "duration must be a number");
            return NULL;
        }
    } else {
        duration = PyTransition::default_duration;
    }

    // Build transition string for _setScene (or call game->changeScene directly)
    if (McRFPy_API::propagatePendingExit()) return NULL;  // #557: nothing after an exit request
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine");
        return NULL;
    }

    // Auto-register if this scene is not currently registered
    if (!game->getScene(self->name)) {
        game->registerScene(self->name, self->scene);
        if (python_scenes.count(self->name) == 0 || python_scenes[self->name] != self) {
            python_scenes[self->name] = self;
            Py_INCREF(self);
        }
    }

    // Call game->changeScene directly with proper transition
    try {
        game->changeScene(self->name, transition_type, duration);
    } catch (const std::runtime_error& e) {  // #451 no display; #755 a transition's targets
        PyErr_SetString(PyExc_RuntimeError, e.what());
        return NULL;
    }
    if (McRFPy_API::propagatePendingExit()) return NULL;  // an on_exit/on_enter asked to exit (#557)

    Py_RETURN_NONE;
}

// children property getter (replaces get_ui method)
static PyObject* PySceneClass_get_children(PySceneObject* self, void* closure)
{
    // #464: this scene's children, not whichever scene holds its name now
    if (!self->scene || !self->scene->ui_elements) {
        PyErr_SetString(PyExc_RuntimeError, "Scene not initialized");
        return NULL;
    }
    return UICollection::pyobject_for(self->scene->children_serial, self->scene->ui_elements,
                                      nullptr, self->scene);
}

// #730 (plan 5): scene.focused. The getter checks the focus first (a removed or hidden focus
// ends there, with its on_unfocus: review S6), so it never reports one that is not focusable.
static PyObject* PySceneClass_get_focused(PySceneObject* self, void* closure)
{
    if (McRFPy_API::propagatePendingExit()) return NULL;   // #557
    if (!self->scene) Py_RETURN_NONE;
    std::shared_ptr<PyScene> scene = self->scene;   // a callback may drop the wrapper's
    std::shared_ptr<UIDrawable> focus = scene->validFocus();
    if (McRFPy_API::propagatePendingExit()) return NULL;
    return mcrf::to_python(focus);
}

static int PySceneClass_set_focused(PySceneObject* self, PyObject* value, void* closure)
{
    if (McRFPy_API::propagatePendingExit()) return -1;   // #557
    if (!self->scene) {
        PyErr_SetString(PyExc_RuntimeError, "Scene not initialized");
        return -1;
    }
    if (!value) {
        PyErr_SetString(PyExc_AttributeError, "cannot delete focused (assign None)");
        return -1;
    }
    std::shared_ptr<PyScene> scene = self->scene;
    std::shared_ptr<UIDrawable> d;
    if (value != Py_None) {
        d = UICollection::drawable_from(value);
        if (!d) {
            PyErr_Format(PyExc_TypeError, "focused must be a drawable or None, not %s",
                         Py_TYPE(value)->tp_name);
            return -1;
        }
        if (!scene->inScene(*d)) {
            PyErr_SetString(PyExc_ValueError, "focused: the drawable is not in this scene");
            return -1;
        }
        if (!scene->focusable(*d)) {
            PyErr_SetString(PyExc_ValueError,
                            "focused: the drawable is hidden (it or an ancestor has visible=False)");
            return -1;
        }
    }
    scene->setFocus(d);
    if (McRFPy_API::propagatePendingExit()) return -1;
    return 0;
}

// on_key property getter
static PyObject* PySceneClass_get_on_key(PySceneObject* self, void* closure)
{
    if (!self->scene || !self->scene->key_callable) {
        Py_RETURN_NONE;
    }

    PyObject* callable = self->scene->key_callable->borrow();
    if (callable && callable != Py_None) {
        Py_INCREF(callable);
        return callable;
    }
    Py_RETURN_NONE;
}

// on_key property setter
static int PySceneClass_set_on_key(PySceneObject* self, PyObject* value, void* closure)
{
    if (!self->scene) {
        PyErr_SetString(PyExc_RuntimeError, "Scene not initialized");
        return -1;
    }

    if (value == Py_None || value == NULL) {
        self->scene->key_unregister();
    } else if (PyCallable_Check(value)) {
        self->scene->key_register(value);
    } else {
        PyErr_SetString(PyExc_TypeError, "on_key must be callable or None");
        return -1;
    }
    return 0;
}

// #495 on_text property getter
static PyObject* PySceneClass_get_on_text(PySceneObject* self, void* closure)
{
    if (!self->scene || !self->scene->text_callable) {
        Py_RETURN_NONE;
    }
    PyObject* callable = self->scene->text_callable->borrow();
    if (callable && callable != Py_None) {
        Py_INCREF(callable);
        return callable;
    }
    Py_RETURN_NONE;
}

// #495 on_text property setter
static int PySceneClass_set_on_text(PySceneObject* self, PyObject* value, void* closure)
{
    if (!self->scene) {
        PyErr_SetString(PyExc_RuntimeError, "Scene not initialized");
        return -1;
    }
    if (value == Py_None || value == NULL) {
        self->scene->text_unregister();
    } else if (PyCallable_Check(value)) {
        self->scene->text_register(value);
    } else {
        PyErr_SetString(PyExc_TypeError, "on_text must be callable or None");
        return -1;
    }
    return 0;
}

PyObject* PySceneClass::get_name(PySceneObject* self, void* closure)
{
    return PyUnicode_FromString(self->name.c_str());
}

PyObject* PySceneClass::get_active(PySceneObject* self, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        Py_RETURN_FALSE;
    }

    // #732 S5a: shown in a window (any window; at most one, plan Q7)
    return PyBool_FromLong(game->windowShowing(self->name) != nullptr);
}

// #118: Scene position getter
static PyObject* PySceneClass_get_pos(PySceneObject* self, void* closure)
{
    if (!self->scene) {
        Py_RETURN_NONE;
    }

    // Create a Vector object
    PyObject* args = Py_BuildValue("(ff)", self->scene->position.x, self->scene->position.y);
    PyObject* result = PyObject_CallObject((PyObject*)&mcrfpydef::PyVectorType, args);
    Py_DECREF(args);
    return result;
}

// #118: Scene position setter
static int PySceneClass_set_pos(PySceneObject* self, PyObject* value, void* closure)
{
    if (!self->scene) {
        PyErr_SetString(PyExc_RuntimeError, "Scene not initialized");
        return -1;
    }

    // The checked converter: a Vector or a 2-sequence of numbers; nan/inf is ValueError (#540)
    mcrf::Vector2f v;
    if (!mcrf::to_vector2f(value, v, "pos")) return -1;
    float x = v.x, y = v.y;

    self->scene->position = mcrf::Vector2f(x, y);
    return 0;
}

// #118: Scene visible getter
static PyObject* PySceneClass_get_visible(PySceneObject* self, void* closure)
{
    if (!self->scene) {
        Py_RETURN_TRUE;
    }

    return PyBool_FromLong(self->scene->visible);
}

// #118: Scene visible setter
static int PySceneClass_set_visible(PySceneObject* self, PyObject* value, void* closure)
{
    if (!self->scene) {
        PyErr_SetString(PyExc_RuntimeError, "Scene not initialized");
        return -1;
    }

    if (!PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "visible must be a boolean");
        return -1;
    }

    const int truth_ = PyObject_IsTrue(value);
    if (truth_ < 0) return -1;
    self->scene->visible = truth_ != 0;
    return 0;
}

// #118: Scene opacity getter
static PyObject* PySceneClass_get_opacity(PySceneObject* self, void* closure)
{
    if (!self->scene) {
        return PyFloat_FromDouble(1.0);
    }

    return PyFloat_FromDouble(self->scene->opacity);
}

// #118: Scene opacity setter
static int PySceneClass_set_opacity(PySceneObject* self, PyObject* value, void* closure)
{
    if (!self->scene) {
        PyErr_SetString(PyExc_RuntimeError, "Scene not initialized");
        return -1;
    }

    float opacity_f = 0.0f;
    if (!mcrf::to_float(value, opacity_f, "opacity")) return -1;
    double opacity = opacity_f;

    // Clamp to valid range
    if (opacity < 0.0) opacity = 0.0;
    if (opacity > 1.0) opacity = 1.0;

    self->scene->opacity = opacity;
    return 0;
}

// Lifecycle callbacks
void PySceneClass::call_on_enter(PySceneObject* self)
{
    PyObject* method = PyObject_GetAttrString((PyObject*)self, "on_enter");
    if (method && PyCallable_Check(method)) {
        PyObject* result = PyObject_CallNoArgs(method);
        if (result) {
            Py_DECREF(result);
        } else {
            mcrf::print_callback_error("Scene on_enter");
        }
        Py_DECREF(method);
    } else {
        // Clear AttributeError if method doesn't exist
        PyErr_Clear();
        Py_XDECREF(method);
    }
}

void PySceneClass::call_on_exit(PySceneObject* self)
{
    PyObject* method = PyObject_GetAttrString((PyObject*)self, "on_exit");
    if (method && PyCallable_Check(method)) {
        PyObject* result = PyObject_CallNoArgs(method);
        if (result) {
            Py_DECREF(result);
        } else {
            mcrf::print_callback_error("Scene on_exit");
        }
        Py_DECREF(method);
    } else {
        // Clear AttributeError if method doesn't exist
        PyErr_Clear();
        Py_XDECREF(method);
    }
}

mcrf::InputResult PySceneClass::call_on_key(PySceneObject* self, const mcrf::InputEvent& ev)
{
    // Look for on_key attribute on the Python object. This handles both:
    // 1. Subclass methods: class MyScene(Scene): def on_key(self, key, action): ...
    // 2. Instance attributes: ts.on_key = lambda k, a: ...  (when subclass shadows property)
    // #730: its return value is the consume signal (truthy consumes; a raise consumes too).
    mcrf::PyRef attr(PyObject_GetAttrString((PyObject*)self, "on_key"));
    if (!attr || attr.get() == Py_None || !PyCallable_Check(attr.get())) {
        PyErr_Clear();   // not callable or None: nothing to call
        return mcrf::InputResult::Pass;
    }
    mcrf::PyRef args(mcrf::key_args(ev));
    if (!args) return mcrf::InputResult::Pass;   // reported: an engine error, not the handler's
    return mcrf::input_result(PyObject_Call(attr.get(), args.get(), NULL), "Scene on_key");
}

// #495: subclass method on_text(self, text) or an instance attribute shadowing the property
mcrf::InputResult PySceneClass::call_on_text(PySceneObject* self, const std::string& utf8)
{
    mcrf::PyRef attr(PyObject_GetAttrString((PyObject*)self, "on_text"));
    if (!attr || attr.get() == Py_None || !PyCallable_Check(attr.get())) {
        PyErr_Clear();
        return mcrf::InputResult::Pass;
    }
    mcrf::PyRef text(PyUnicode_DecodeUTF8(utf8.data(), utf8.size(), "strict"));
    // #730: its return value is the consume signal (truthy consumes; a raise consumes too).
    return mcrf::input_result(text ? PyObject_CallFunctionObjArgs(attr.get(), text.get(), NULL) : NULL,
                              "Scene on_text");
}

// #823: the base Scene.update(dt) is a documented no-op; the engine never calls it.
static PyObject* PySceneClass_update(PySceneObject* self, PyObject* args)
{
    double dt;
    if (!PyArg_ParseTuple(args, "d", &dt)) return NULL;
    Py_RETURN_NONE;
}

void PySceneClass::call_update(PySceneObject* self, float dt)
{
    // #343: a non-subclassed mcrfpy.Scene has no instance __dict__ and only the base
    // no-op update(), so skip the per-frame attribute lookup entirely (the common case).
    if ((PyObject*)Py_TYPE(self) == (PyObject*)&mcrfpydef::PySceneType) {
        return;
    }
    mcrf::PyRef method(PyObject_GetAttrString((PyObject*)self, "update"));
    if (!method) {
        PyErr_Clear();
        return;
    }
    // #823: the base class now has update(), so a subclass that does not override it
    // finds the base no-op: do not call it. (An instance attribute `update` still counts.)
    if (PyCFunction_Check(method.get()) &&
        PyCFunction_GET_FUNCTION(method.get()) == (PyCFunction)PySceneClass_update) {
        return;
    }
    if (!PyCallable_Check(method.get())) return;
    mcrf::PyRef result(PyObject_CallFunction(method.get(), "f", dt));
    if (!result) mcrf::print_callback_error("Scene update");
}

void PySceneClass::call_on_resize(PySceneObject* self, mcrf::Vector2u new_size)
{
    PyObject* method = PyObject_GetAttrString((PyObject*)self, "on_resize");
    if (method && PyCallable_Check(method)) {
        // Create a Vector object to pass
        PyObject* args = Py_BuildValue("(ff)", (float)new_size.x, (float)new_size.y);
        PyObject* vector = PyObject_CallObject((PyObject*)&mcrfpydef::PyVectorType, args);
        Py_DECREF(args);

        if (!vector) {
            PyErr_Print();
            Py_DECREF(method);
            return;
        }

        PyObject* result = PyObject_CallFunctionObjArgs(method, vector, NULL);
        Py_DECREF(vector);
        if (result) {
            Py_DECREF(result);
        } else {
            mcrf::print_callback_error("Scene on_resize");
        }
        Py_DECREF(method);
    } else {
        // Clear AttributeError if method doesn't exist
        PyErr_Clear();
        Py_XDECREF(method);
    }
}

// registered property getter
static PyObject* PySceneClass_get_registered(PySceneObject* self, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game || !self->scene) {
        Py_RETURN_FALSE;
    }

    // Check if THIS scene object is the one registered under this name
    // (not just that a scene with this name exists)
    Scene* registered_scene = game->getScene(self->name);
    return PyBool_FromLong(registered_scene == self->scene.get());
}

// Properties
PyGetSetDef PySceneClass::getsetters[] = {
    {"name", (getter)get_name, NULL,
     MCRF_PROPERTY(name, "Scene name (str, read-only). Unique identifier for this scene."), NULL},
    {"active", (getter)get_active, NULL,
     MCRF_PROPERTY(active, "Whether this scene is currently active (bool, read-only). Only one scene can be active at a time."), NULL},
    {"registered", (getter)PySceneClass_get_registered, NULL,
     MCRF_PROPERTY(registered, "Whether this scene is registered with the game engine (bool, read-only). "
         "Unregistered scenes still exist but won't receive lifecycle callbacks."), NULL},
    // #118: Scene-level UIDrawable-like properties
    {"pos", (getter)PySceneClass_get_pos, (setter)PySceneClass_set_pos,
     MCRF_PROPERTY(pos, "Scene position offset (Vector). Applied to all UI elements when drawing and when hit-testing the pointer."), NULL},
    {"visible", (getter)PySceneClass_get_visible, (setter)PySceneClass_set_visible,
     MCRF_PROPERTY(visible, "Scene visibility (bool). If False, the scene is not rendered and takes no pointer input (keys still reach on_key)."), NULL},
    {"opacity", (getter)PySceneClass_get_opacity, (setter)PySceneClass_set_opacity,
     MCRF_PROPERTY(opacity, "Scene opacity (0.0-1.0). Applied to all UI elements during rendering."), NULL},
    // #151: Consistent Scene API
    {"children", (getter)PySceneClass_get_children, NULL,
     MCRF_PROPERTY(children, "UI element collection for this scene (UICollection, read-only). "
         "Use to add, remove, or iterate over UI elements. Changes are reflected immediately."), NULL},
    {"on_key", (getter)PySceneClass_get_on_key, (setter)PySceneClass_set_on_key,
     MCRF_PROPERTY(on_key, "Keyboard event handler (Callable | None). "
         "Called with (key: Key, action: InputState) for every key event while the scene is current, before "
         "the focused drawable. A truthy return consumes the key; None or False passes it to the focused drawable's "
         "on_key, then its ancestors' (when nothing is focused, nothing else sees it). PRESSED, REPEATED and "
         "RELEASED are routed separately; a key still held when the window loses focus gets its RELEASED then, "
         "with window.focused already False, before window.on_unfocus. A scene subclass may define on_key(self, key, action) instead. "
         "Set to None to remove the handler." MCRF_INPUT_GUIDE), NULL},
    {"on_text", (getter)PySceneClass_get_on_text, (setter)PySceneClass_set_on_text,
     MCRF_PROPERTY(on_text, "Text-entry handler (callable or None). "
         "Function receives (text: str): the characters a key press typed, after keyboard "
         "layout, dead-key and IME processing (one UTF-8 str, normally a single code point). "
         "Separate from on_key, which reports physical keys; control characters (Enter, "
         "Backspace, Tab, Escape) are not text and arrive only through on_key. "
         "Runs before the focused drawable: a truthy return consumes the text, None or False passes it to the "
         "focused drawable's on_text, then its ancestors'. "
         "Set to None to remove the handler." MCRF_INPUT_GUIDE), NULL},
    {"focused", (getter)PySceneClass_get_focused, (setter)PySceneClass_set_focused,
     MCRF_PROPERTY(focused, "The drawable that keys and text go to after on_key / on_text "
         "(Drawable | None). Keys reach on_key first; a truthy return consumes them, otherwise "
         "they go to the focused drawable's on_key, then its ancestors'. Assign a visible "
         "drawable of this scene (ValueError otherwise) or None. Reading it ends a focus whose "
         "drawable was removed or hidden (its on_unfocus runs). Each scene remembers its own: "
         "leaving the scene runs the drawable's on_unfocus, coming back its on_focus (if it is "
         "still in the scene and visible); set on a scene that is not current, on_focus waits "
         "until it is. A press on a drawable with on_click and on_key or on_text focuses it; any other press clears it." MCRF_INPUT_GUIDE), NULL},
    {NULL}
};

// Scene.realign() - recalculate alignment for all children
static PyObject* PySceneClass_realign(PySceneObject* self, PyObject* args)
{
    if (!self->scene || !self->scene->ui_elements) {
        Py_RETURN_NONE;
    }

    // Iterate through all UI elements and realign those with alignment set
    for (auto& drawable : *self->scene->ui_elements) {
        if (drawable && drawable->align_type != AlignmentType::NONE) {
            drawable->applyAlignment();
        }
    }

    Py_RETURN_NONE;
}

// Scene.register() - add scene to GameEngine's registry
static PyObject* PySceneClass_register(PySceneObject* self, PyObject* args)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine");
        return NULL;
    }

    if (!self->scene) {
        PyErr_SetString(PyExc_RuntimeError, "Scene not initialized");
        return NULL;
    }

    // Take the name from any other scene that has it (#464)
    take_scene_name(self, self->name, game);

    Py_RETURN_NONE;
}

// Scene.unregister() - remove scene from GameEngine's registry (but keep Python object alive)
static PyObject* PySceneClass_unregister(PySceneObject* self, PyObject* args)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine");
        return NULL;
    }

    // Remove from GameEngine's scenes map
    game->unregisterScene(self->name);

    // Remove from python_scenes callback registry
    if (python_scenes.count(self->name) > 0 && python_scenes[self->name] == self) {
        Py_DECREF(self);
        python_scenes.erase(self->name);
    }

    // Note: self->scene shared_ptr still holds the C++ object!
    // The scene survives because this PySceneObject still has a reference

    Py_RETURN_NONE;
}

// Methods
PyMethodDef PySceneClass::methods[] = {
    {"activate", (PyCFunction)activate, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(SceneClass, activate,
         MCRF_SIG("(transition: Transition = None, duration: float = None)", "None"),
         MCRF_DESC("Make this the active scene with optional transition effect."),
         MCRF_ARGS_START
         MCRF_ARG("transition", "Transition type (mcrfpy.Transition enum). Defaults to mcrfpy.default_transition")
         MCRF_ARG("duration", "Transition duration in seconds. Defaults to mcrfpy.default_transition_duration")
         MCRF_RETURNS("None")
         MCRF_NOTE("Shows this scene in the main window (mcrfpy.window.scene). Deactivates the current scene and activates this one. Lifecycle callbacks (on_exit, on_enter) are triggered.")
     )},
    {"update", (PyCFunction)PySceneClass_update, METH_VARARGS,
     MCRF_METHOD(SceneClass, update,
         MCRF_SIG("(dt: float)", "None"),
         MCRF_DESC("Per-frame hook: override in a subclass. The base method does nothing and is never called."),
         MCRF_ARGS_START
         MCRF_ARG("dt", "Seconds since the previous frame (the argument of step() under headless stepping)")
         MCRF_RETURNS("None")
         MCRF_NOTE("Runs once per frame for the scene shown in each window, after timers and before animations, "
                   "input and drawing, so it sees the input of the previous frame. A subclass method or an "
                   "instance attribute named update is called. An exception is reported as any callback's "
                   "(mcrfpy.config.exit_on_exception stops the run, #569).")
         MCRF_LINK("docs/input.md", "Frame order")
     )},
    {"realign", (PyCFunction)PySceneClass_realign, METH_NOARGS,
     MCRF_METHOD(SceneClass, realign,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Recalculate alignment for all children with alignment set."),
         MCRF_NOTE("Call this after window resize or when game_resolution changes. "
                   "For responsive layouts, connect this to on_resize callback.")
     )},
    {"register", (PyCFunction)PySceneClass_register, METH_NOARGS,
     MCRF_METHOD(SceneClass, register,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Register this scene with the game engine."),
         MCRF_NOTE("Makes the scene available for activation and receives lifecycle callbacks. "
                   "If another scene has the same name, that scene is unregistered and keeps its children; "
                   "if it was being shown, this scene is shown instead. "
                   "Called automatically by activate() if needed.")
     )},
    {"unregister", (PyCFunction)PySceneClass_unregister, METH_NOARGS,
     MCRF_METHOD(SceneClass, unregister,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Unregister this scene from the game engine."),
         MCRF_NOTE("Removes the scene from the engine's registry but keeps the Python object alive. "
                   "The scene's UI elements and state are preserved. Call register() to re-add it. "
                   "Useful for temporary scenes or scene pooling.")
     )},
    {NULL}
};

// #183: Lookup scene by name (returns new reference or nullptr)
PyObject* PySceneClass::get_scene_by_name(const std::string& name)
{
    if (name.empty()) return nullptr;

    if (python_scenes.count(name) > 0) {
        PyObject* scene_obj = (PyObject*)python_scenes[name];
        Py_INCREF(scene_obj);
        return scene_obj;
    }

    return nullptr;
}

// Helper function to trigger lifecycle events
void McRFPy_API::triggerSceneChange(const std::string& from_scene, const std::string& to_scene)
{
    // Call on_exit for the old scene
    if (!from_scene.empty() && python_scenes.count(from_scene) > 0) {
        PySceneClass::call_on_exit(python_scenes[from_scene]);
    }

    // Call on_enter for the new scene (#557: not once on_exit asked to exit)
    if (!McRFPy_API::exitPending() && !to_scene.empty() && python_scenes.count(to_scene) > 0) {
        PySceneClass::call_on_enter(python_scenes[to_scene]);
    }
}

// #732 S5a: a window's scene's update(dt) (the engine calls it for every window's scene)
void McRFPy_API::updatePythonScene(const std::string& scene, float dt)
{
    auto it = python_scenes.find(scene);
    if (it != python_scenes.end()) PySceneClass::call_update(it->second, dt);
}

// on_resize for the scene of the window that was resized
void McRFPy_API::triggerResize(const std::string& scene, mcrf::Vector2u new_size)
{
    auto it = python_scenes.find(scene);
    if (it != python_scenes.end()) PySceneClass::call_on_resize(it->second, new_size);
}

// Key events for the window's scene's subclass on_key method (#730: its result is returned)
mcrf::InputResult McRFPy_API::triggerKeyEvent(const std::string& scene, const mcrf::InputEvent& ev)
{
    auto it = python_scenes.find(scene);
    if (it == python_scenes.end()) return mcrf::InputResult::Pass;
    return PySceneClass::call_on_key(it->second, ev);
}

// #495: subclass on_text(self, text) for the window's scene (#730: its result is returned)
mcrf::InputResult McRFPy_API::triggerTextEvent(const std::string& scene, const std::string& utf8)
{
    auto it = python_scenes.find(scene);
    if (it == python_scenes.end()) return mcrf::InputResult::Pass;
    return PySceneClass::call_on_text(it->second, utf8);
}

// #151, #731 B6: a window's scene (Window.scene; mcrfpy.current_scene is window 0's).
PyObject* PySceneClass::scene_of(const mcrf::EngineWindow& window)
{
    auto it = python_scenes.find(window.scene);
    if (it != python_scenes.end()) return Py_NewRef((PyObject*)it->second);
    // The bootstrap scene, or one made from C++: not one of Python's
    Py_RETURN_NONE;
}

int PySceneClass::set_scene_of(mcrf::EngineWindow& window, PyObject* value)
{
    if (McRFPy_API::propagatePendingExit()) return -1;  // #557: nothing after an exit request
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine");
        return -1;
    }
    if (!value) {
        PyErr_SetString(PyExc_AttributeError, "cannot delete a window's scene");
        return -1;
    }
    // GameEngine::changeScene switches the main window, the only one until #732.
    // main window: Window.scene of another window is S5b
    if (&window != &game->mainWindow()) {
        PyErr_Format(PyExc_RuntimeError, "window %u cannot show a scene in this version (#732)",
                     (unsigned)window.id);
        return -1;
    }

    // Accept Scene object or string name
    const char* scene_name = nullptr;

    if (PyUnicode_Check(value)) {
        scene_name = PyUnicode_AsUTF8(value);
    } else {
        // Check if value is a Scene or Scene subclass
        if (PyObject_TypeCheck(value, &mcrfpydef::PySceneType)) {
            PySceneObject* scene_obj = (PySceneObject*)value;
            scene_name = scene_obj->name.c_str();
        } else {
            PyErr_Format(PyExc_TypeError, "Window.scene / current_scene must be a Scene or a "
                         "scene name (str), not %.200s", Py_TYPE(value)->tp_name);
            return -1;
        }
    }

    if (!scene_name) {
        PyErr_SetString(PyExc_ValueError, "Invalid scene name");
        return -1;
    }

    // Verify scene exists
    if (!game->getScene(scene_name)) {
        PyErr_Format(PyExc_KeyError, "Scene '%s' does not exist", scene_name);
        return -1;
    }

    // Use changeScene with default transition settings
    try {
        game->changeScene(scene_name, PyTransition::default_transition, PyTransition::default_duration);
    } catch (const std::runtime_error& e) {  // #451 no display; #755 a transition's targets
        PyErr_SetString(PyExc_RuntimeError, e.what());
        return -1;
    }
    if (McRFPy_API::propagatePendingExit()) return -1;  // #557

    return 0;
}

// #151: Get all scenes as a tuple of Python Scene objects
PyObject* McRFPy_API::api_get_scenes()
{
    PyObject* tuple = PyTuple_New(python_scenes.size());
    if (!tuple) return NULL;

    Py_ssize_t i = 0;
    for (auto& pair : python_scenes) {
        PyObject* scene_obj = (PyObject*)pair.second;
        Py_INCREF(scene_obj);
        PyTuple_SET_ITEM(tuple, i, scene_obj);
        i++;
    }

    return tuple;
}