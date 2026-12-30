#pragma once
#include "Common.h"
#include "Python.h"
#include "InputEvent.h"   // mcrf::WindowId

// Forward declarations
class GameEngine;
namespace mcrf { struct EngineWindow; }

// #731 B6: an mcrfpy.Window is a view onto one of the engine's windows (src/EngineWindow.h),
// named by its id; an identity type (PyWrap.h): one wrapper per window, kept alive by the
// window's identity pin while the engine has the window.
typedef struct {
    PyObject_HEAD
    mcrf::WindowId id;      // the EngineWindow this is (0: the main window)
    PyObject* weakreflist;  // Required by the wrapper cache (#430)
} PyWindowObject;

class PyWindow
{
public:
    // Static methods for Python type
    static PyObject* get(PyObject* cls, PyObject* args);
    // THE wrapper of `window`: the live one, else a new registered one, pinned while the
    // engine has the window. New reference, or nullptr with an error set.
    static PyObject* pyobject_for(mcrf::EngineWindow& window);
    // The main window's wrapper: mcrfpy.window and Window.get() (#184, #430).
    static PyObject* instance();
    static PyObject* repr(PyWindowObject* self);
    
    // Getters and setters for window properties
    static PyObject* get_resolution(PyWindowObject* self, void* closure);
    static int set_resolution(PyWindowObject* self, PyObject* value, void* closure);
    static PyObject* get_fullscreen(PyWindowObject* self, void* closure);
    static int set_fullscreen(PyWindowObject* self, PyObject* value, void* closure);
    static PyObject* get_vsync(PyWindowObject* self, void* closure);
    static int set_vsync(PyWindowObject* self, PyObject* value, void* closure);
    static PyObject* get_title(PyWindowObject* self, void* closure);
    static int set_title(PyWindowObject* self, PyObject* value, void* closure);
    static PyObject* get_visible(PyWindowObject* self, void* closure);
    static int set_visible(PyWindowObject* self, PyObject* value, void* closure);
    static PyObject* get_framerate_limit(PyWindowObject* self, void* closure);
    static int set_framerate_limit(PyWindowObject* self, PyObject* value, void* closure);
    static PyObject* get_game_resolution(PyWindowObject* self, void* closure);
    static int set_game_resolution(PyWindowObject* self, PyObject* value, void* closure);
    static PyObject* get_console_key(PyWindowObject* self, void* closure);
    static int set_console_key(PyWindowObject* self, PyObject* value, void* closure);
    static PyObject* get_explorer_key(PyWindowObject* self, void* closure);
    static int set_explorer_key(PyWindowObject* self, PyObject* value, void* closure);
    static PyObject* get_profiler_key(PyWindowObject* self, void* closure);
    static int set_profiler_key(PyWindowObject* self, PyObject* value, void* closure);
    static PyObject* get_scaling_mode(PyWindowObject* self, void* closure);
    static int set_scaling_mode(PyWindowObject* self, PyObject* value, void* closure);
    // #591: focus callbacks and state
    static PyObject* get_on_focus(PyWindowObject* self, void* closure);
    static int set_on_focus(PyWindowObject* self, PyObject* value, void* closure);
    static PyObject* get_on_unfocus(PyWindowObject* self, void* closure);
    static int set_on_unfocus(PyWindowObject* self, PyObject* value, void* closure);
    static PyObject* get_focused(PyWindowObject* self, void* closure);
    // #731 B6: the window's scene (mcrfpy.current_scene is the main window's)
    static PyObject* get_scene(PyWindowObject* self, void* closure);
    static PyObject* get_transition(PyWindowObject* self, void* closure);   // #725
    static int set_scene(PyWindowObject* self, PyObject* value, void* closure);
    // #591: run `window`'s on_focus (gained) or on_unfocus (lost), if set. Called by
    // GameEngine when the window's focus changes; errors go through
    // mcrf::print_callback_error (#569).
    static void call_focus_callback(mcrf::EngineWindow& window, bool gained);
    
    // #732 S1: window styles (closure: the property's row in PyWindow.cpp), position, work area
    static PyObject* get_style(PyWindowObject* self, void* closure);
    static int set_style(PyWindowObject* self, PyObject* value, void* closure);
    static PyObject* get_pos(PyWindowObject* self, void* closure);
    static int set_pos(PyWindowObject* self, PyObject* value, void* closure);
    static PyObject* get_work_area(PyWindowObject* self, void* closure);

    // Methods
    static PyObject* show(PyWindowObject* self, PyObject* args);
    static PyObject* hide(PyWindowObject* self, PyObject* args);
    static PyObject* center(PyWindowObject* self, PyObject* args);
    static PyObject* screenshot(PyWindowObject* self, PyObject* args, PyObject* kwds);
    
    static PyGetSetDef getsetters[];
    static PyMethodDef methods[];
    
};

namespace mcrfpydef {
    inline PyTypeObject PyWindowType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.Window",
        .tp_basicsize = sizeof(PyWindowObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)[](PyObject* self) {
            // While the engine has the window its identity pin holds the wrapper; after that
            // (exit teardown, #468) the wrapper dies with its last reference.
            if (((PyWindowObject*)self)->weakreflist) PyObject_ClearWeakRefs(self);
            Py_TYPE(self)->tp_free(self);
        },
        .tp_repr = (reprfunc)PyWindow::repr,
        .tp_flags = Py_TPFLAGS_DEFAULT,
        .tp_doc = PyDoc_STR(
            "Window()\n\n"
            "A window of the game: its scene, size, title, scaling and focus. mcrfpy.window (or "
            "Window.get()) is the main window, the only one in this version: Window() raises "
            "RuntimeError (#732).\n\n"
            "Properties:\n"
            "    scene (Scene | None): the scene the window shows; mcrfpy.current_scene is "
            "mcrfpy.window.scene.\n"),
        .tp_weaklistoffset = offsetof(PyWindowObject, weakreflist),
        .tp_methods = nullptr,  // Set in McRFPy_API.cpp after definition
        .tp_getset = nullptr,   // Set in McRFPy_API.cpp after definition
        .tp_new = [](PyTypeObject* type, PyObject* args, PyObject* kwds) -> PyObject* {
            // #731 B6: a window is opened by the engine; a second one is #732.
            PyErr_SetString(PyExc_RuntimeError, "a second window is not available in this version (#732)");
            return NULL;
        }
    };
}