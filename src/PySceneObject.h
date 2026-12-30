#pragma once
#include "Common.h"
#include "Python.h"
#include <string>
#include <memory>
#include "InputEvent.h"

// Forward declarations
class PyScene;
class Scene;

// Python object structure for Scene
typedef struct {
    PyObject_HEAD
    std::string name;
    std::shared_ptr<PyScene> scene;  // Reference to the C++ scene
    bool initialized;
} PySceneObject;

// C++ interface for Python Scene class
namespace mcrf { struct EngineWindow; }

class PySceneClass
{
public:
    // Type methods
    static PyObject* __new__(PyTypeObject* type, PyObject* args, PyObject* kwds);
    static int __init__(PySceneObject* self, PyObject* args, PyObject* kwds);
    static void __dealloc(PyObject* self);
    // #468: release the registry's reference to every registered Scene.
    static void release_registry();
    static int traverse(PyObject* self, visitproc visit, void* arg);  // #441
    static int clear(PyObject* self);
    static PyObject* __repr__(PySceneObject* self);
    
    // Scene methods
    static PyObject* activate(PySceneObject* self, PyObject* args, PyObject* kwds);
    
    // Properties
    static PyObject* get_name(PySceneObject* self, void* closure);
    static PyObject* get_active(PySceneObject* self, void* closure);
    
    // Lifecycle callbacks (called from C++)
    static void call_on_enter(PySceneObject* self);
    static void call_on_exit(PySceneObject* self);
    // #730: the handler's result (truthy consumes; mcrf::input_result)
    static mcrf::InputResult call_on_key(PySceneObject* self, const mcrf::InputEvent& ev);
    static mcrf::InputResult call_on_text(PySceneObject* self, const std::string& utf8);  // #495
    static void call_update(PySceneObject* self, float dt);
    static void call_on_resize(PySceneObject* self, mcrf::Vector2u new_size);

    // #183: Lookup scene by name (returns new reference or nullptr)
    static PyObject* get_scene_by_name(const std::string& name);
    // #731 B6: a window's scene, mcrfpy.Window.scene (mcrfpy.current_scene is the main
    // window's, through the same two functions). scene_of: the Scene, or None when the
    // current scene is not one of Python's. set_scene_of: a Scene or a registered scene's
    // name, switched to with the default transition; 0, or -1 with an error set.
    static PyObject* scene_of(const mcrf::EngineWindow& window);
    static int set_scene_of(mcrf::EngineWindow& window, PyObject* value);

    // #464: the live Python object for a C++ scene, registered or not (new reference),
    // or nullptr when it has none (a scene made in C++).
    static PyObject* wrapper_for(const Scene* scene);

    static PyGetSetDef getsetters[];
    static PyMethodDef methods[];
};

namespace mcrfpydef {
    inline PyTypeObject PySceneType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.Scene",
        .tp_basicsize = sizeof(PySceneObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)PySceneClass::__dealloc,
        .tp_repr = (reprfunc)PySceneClass::__repr__,
        .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE | Py_TPFLAGS_HAVE_GC,  // Allow subclassing
        .tp_doc = PyDoc_STR(
            "Scene(name: str)\n\n"
            "Object-oriented scene management with lifecycle callbacks.\n\n"
            "This is the recommended approach for scene management, replacing module-level\n"
            "functions like createScene(), setScene(), and sceneUI(). Key advantage: you can\n"
            "set on_key handlers on ANY scene, not just the currently active one.\n\n"
            "Args:\n"
            "    name: Unique identifier for this scene. Used for scene transitions.\n\n"
            "Properties:\n"
            "    name (str, read-only): Scene's unique identifier.\n"
            "    active (bool, read-only): Whether this scene is currently displayed.\n"
            "    children (UICollection, read-only): UI elements in this scene. Modify to add/remove elements.\n"
            "    on_key (callable): Keyboard handler, called with (key: Key, action: InputState) before\n"
            "        the focused drawable; a truthy return consumes the key. Set on ANY scene.\n"
            "    on_text (callable): Text-entry handler, called with (text: str), routed as on_key is.\n"
            "    focused (Drawable | None): The drawable that keys and text go to after on_key / on_text.\n"
            "    pos (Vector): Position offset for all UI elements (drawing and pointer input).\n"
            "    visible (bool): Whether the scene renders and takes pointer input.\n"
            "    opacity (float): Scene transparency (0.0-1.0).\n\n"
            "Lifecycle Callbacks (override in subclass):\n"
            "    on_enter(): Called when scene becomes active via activate().\n"
            "    on_exit(): Called when scene is deactivated (another scene activates).\n"
            "    on_key(key: Key, action: InputState): Keyboard events (subclass method); return truthy to consume.\n"
            "    on_text(text: str): Typed text (subclass method); return truthy to consume.\n"
            "    update(dt: float): Called once per frame with delta time in seconds, after timers and before\n"
            "        animations, input and drawing (Scene.update is a no-op to override; see docs/input.md, Frame order).\n"
            "    on_resize(new_size: Vector): Called when window is resized.\n\n"
            "Example:\n"
            "    # Basic usage (replacing module functions):\n"
            "    scene = mcrfpy.Scene('main_menu')\n"
            "    scene.children.append(mcrfpy.Caption(text='Welcome', pos=(100, 100)))\n"
            "    scene.on_key = lambda key, action: print(f'Key: {key}')\n"
            "    scene.activate()  # Switch to this scene\n\n"
            "    # Subclassing for lifecycle:\n"
            "    class GameScene(mcrfpy.Scene):\n"
            "        def on_enter(self):\n"
            "            print('Game started!')\n"
            "        def update(self, dt):\n"
            "            self.player.move(dt)\n\n"
            "See also: Input guide: the event model (docs/input.md)\n"
        ),
        .tp_traverse = PySceneClass::traverse,
        .tp_clear = PySceneClass::clear,
        .tp_methods = nullptr,  // Set in McRFPy_API.cpp
        .tp_getset = nullptr,   // Set in McRFPy_API.cpp
        .tp_init = (initproc)PySceneClass::__init__,
        .tp_new = PySceneClass::__new__,
    };
}