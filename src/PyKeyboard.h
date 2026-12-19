#pragma once
#include "Common.h"
#include "Python.h"

// Singleton keyboard state object
typedef struct {
    PyObject_HEAD
} PyKeyboardObject;

class PyKeyboard
{
public:
    // Python getters - report the modifiers of the key event being handled (#497)
    static PyObject* get_shift(PyObject* self, void* closure);
    static PyObject* get_ctrl(PyObject* self, void* closure);
    static PyObject* get_alt(PyObject* self, void* closure);
    static PyObject* get_system(PyObject* self, void* closure);

    // #613: mcrfpy.keyboard[key] -> bool, mcrfpy.keyboard.pressed -> frozenset[Key]
    static PyObject* subscript(PyObject* self, PyObject* key);
    static PyObject* get_pressed(PyObject* self, void* closure);

    static PyObject* repr(PyObject* obj);
    static PyGetSetDef getsetters[];
    static PyMappingMethods mapping;
};

namespace mcrfpydef {
    inline PyTypeObject PyKeyboardType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.Keyboard",
        .tp_basicsize = sizeof(PyKeyboardObject),
        .tp_itemsize = 0,
        .tp_repr = PyKeyboard::repr,
        .tp_as_mapping = &PyKeyboard::mapping,
        .tp_flags = Py_TPFLAGS_DEFAULT,
        .tp_doc = PyDoc_STR(
            "Keyboard()\n\n"
            "Keyboard state singleton. Use the existing mcrfpy.keyboard instance rather than constructing one.\n\n"
            "keyboard[key: Key | int | str] -> bool: is the key held right now? key is a mcrfpy.Key, its integer value or a key name "
            "(keyboard[mcrfpy.Key.A], keyboard[\"A\"]). Read-only.\n"
            "keyboard.pressed -> frozenset[Key]: every held key.\n"
            "keyboard.shift / ctrl / alt / system: the modifiers carried by the key event being handled.\n\n"
            "Held state is derived from the engine's key event stream (PRESSED sets, RELEASED clears, "
            "REPEATED changes nothing), not polled from the hardware, so automation.keyDown/keyUp, "
            "headless runs and the web backend agree. It is updated before on_key runs, is not "
            "scene-specific, and is cleared when the window loses focus (no RELEASED is dispatched "
            "to on_key for those keys). Keys a developer tool takes are not held for the game: "
            "nothing is held while a developer tool (console, editor, explorer) has the keyboard focus, "
            "the held set is cleared when it takes the keyboard, and the console/explorer/profiler "
            "hotkeys never count."),
        .tp_getset = PyKeyboard::getsetters,
        .tp_new = PyType_GenericNew,
    };
}
