#include "PyMouseButton.h"
#include <sstream>

// Static storage for cached enum class reference
PyObject* PyMouseButton::mouse_button_enum_class = nullptr;

// MouseButton entries - maps enum name to value
struct MouseButtonEntry {
    const char* name;       // Python enum name (UPPER_SNAKE_CASE)
    int value;              // Integer value (matches mcrf::MouseButton)
    const char* action;     // automation's button="..." name (#428)
};

// #730: the wheel is not a button: it is on_scroll(pos, delta), so the table has the five buttons only.

static const MouseButtonEntry mouse_button_table[] = {
    {"LEFT", mcrf::MouseButton::Left, "left"},
    {"RIGHT", mcrf::MouseButton::Right, "right"},
    {"MIDDLE", mcrf::MouseButton::Middle, "middle"},
    {"X1", mcrf::MouseButton::XButton1, "x1"},
    {"X2", mcrf::MouseButton::XButton2, "x2"},
};

static const int NUM_MOUSE_BUTTON_ENTRIES = sizeof(mouse_button_table) / sizeof(mouse_button_table[0]);

// Memoized members, indexed like mouse_button_table (strong refs, interpreter lifetime).
static PyObject* mouse_button_members[NUM_MOUSE_BUTTON_ENTRIES] = {};

void PyMouseButton::release_statics() {
    for (auto& member : mouse_button_members) Py_CLEAR(member);
    Py_CLEAR(mouse_button_enum_class);
}

PyObject* PyMouseButton::member_for(const mcrf::InputEvent& ev) {
    const int value = static_cast<int>(ev.button);
    for (int i = 0; i < NUM_MOUSE_BUTTON_ENTRIES; i++) {
        if (mouse_button_table[i].value != value) continue;
        if (!mouse_button_enum_class) {
            PyErr_SetString(PyExc_RuntimeError, "MouseButton enum class not initialized");
            return nullptr;
        }
        if (!mouse_button_members[i]) {
            mouse_button_members[i] = PyObject_CallFunction(
                mouse_button_enum_class, "i", mouse_button_table[i].value);
            if (!mouse_button_members[i]) return nullptr;
        }
        Py_INCREF(mouse_button_members[i]);
        return mouse_button_members[i];
    }
    PyErr_Format(PyExc_ValueError, "no MouseButton member for button %d", value);
    return nullptr;
}

int PyMouseButton::button_from_action_name(const char* name, mcrf::MouseButton* out_button) {
    for (int i = 0; i < NUM_MOUSE_BUTTON_ENTRIES; i++) {
        if (strcmp(name, mouse_button_table[i].action) != 0) continue;
        *out_button = static_cast<mcrf::MouseButton>(mouse_button_table[i].value);
        return 1;
    }
    PyErr_Format(PyExc_ValueError,
        "unknown button '%s': expected 'left', 'right', 'middle', 'x1' or 'x2'", name);
    return 0;
}

PyObject* PyMouseButton::create_enum_class(PyObject* module) {
    // Build the enum definition dynamically from the table
    std::ostringstream code;
    code << "from enum import IntEnum\n\n";

    code << "class MouseButton(IntEnum):\n";
    code << "    \"\"\"Enum representing mouse buttons. The wheel is not a button: see on_scroll.\n";
    code << "    \n";
    code << "    on_click and on_cell_click receive one of these. The 0.6 members SCROLL_UP,\n";
    code << "    SCROLL_DOWN, SCROLL_LEFT and SCROLL_RIGHT were removed in #730: the wheel calls\n";
    code << "    on_scroll(pos, delta) instead. See also: docs/input.md\n";
    code << "    \n";
    code << "    Values:\n";
    code << "        LEFT: Left mouse button\n";
    code << "        RIGHT: Right mouse button\n";
    code << "        MIDDLE: Middle mouse button / scroll wheel click\n";
    code << "        X1: Extra mouse button 1\n";
    code << "        X2: Extra mouse button 2\n";
    code << "    \"\"\"\n";

    // Add enum members
    for (int i = 0; i < NUM_MOUSE_BUTTON_ENTRIES; i++) {
        code << "    " << mouse_button_table[i].name << " = " << mouse_button_table[i].value << "\n";
    }

    code << "\n";
    code << "MouseButton.__hash__ = lambda self: hash(int(self))\n";
    code << "MouseButton.__repr__ = lambda self: f\"{type(self).__name__}.{self.name}\"\n";
    code << "MouseButton.__str__ = lambda self: self.name\n";

    std::string code_str = code.str();

    // Create globals with builtins
    PyObject* globals = PyDict_New();
    if (!globals) return NULL;

    PyObject* builtins = PyEval_GetBuiltins();
    PyDict_SetItemString(globals, "__builtins__", builtins);

    PyObject* locals = PyDict_New();
    if (!locals) {
        Py_DECREF(globals);
        return NULL;
    }

    // Execute the code to create the enum
    PyObject* result = PyRun_String(code_str.c_str(), Py_file_input, globals, locals);
    if (!result) {
        Py_DECREF(globals);
        Py_DECREF(locals);
        return NULL;
    }
    Py_DECREF(result);

    // Get the MouseButton class from locals
    PyObject* mouse_button_class = PyDict_GetItemString(locals, "MouseButton");
    if (!mouse_button_class) {
        PyErr_SetString(PyExc_RuntimeError, "Failed to create MouseButton enum class");
        Py_DECREF(globals);
        Py_DECREF(locals);
        return NULL;
    }

    Py_INCREF(mouse_button_class);

    // Cache the reference for fast type checking
    mouse_button_enum_class = mouse_button_class;
    Py_INCREF(mouse_button_enum_class);

    // Add to module
    if (PyModule_AddObject(module, "MouseButton", mouse_button_class) < 0) {
        Py_DECREF(mouse_button_class);
        Py_DECREF(globals);
        Py_DECREF(locals);
        mouse_button_enum_class = nullptr;
        return NULL;
    }

    Py_DECREF(globals);
    Py_DECREF(locals);

    return mouse_button_class;
}

int PyMouseButton::from_arg(PyObject* arg, mcrf::MouseButton* out_button) {
    // Accept MouseButton enum member
    if (mouse_button_enum_class && PyObject_TypeCheck(arg, (PyTypeObject*)mouse_button_enum_class)) {
        PyObject* value = PyObject_GetAttrString(arg, "value");
        if (!value) {
            return 0;
        }
        long val = PyLong_AsLong(value);
        Py_DECREF(value);
        if (val == -1 && PyErr_Occurred()) {
            return 0;
        }
        if (val >= 0 && val <= 4) {
            *out_button = static_cast<mcrf::MouseButton>(val);
            return 1;
        }
        PyErr_Format(PyExc_ValueError,
            "Invalid MouseButton value: %ld.", val);
        return 0;
    }

    // Accept int
    if (PyLong_Check(arg)) {
        long val = PyLong_AsLong(arg);
        if (val == -1 && PyErr_Occurred()) {
            return 0;
        }
        if (val >= 0 && val <= 4) {
            *out_button = static_cast<mcrf::MouseButton>(val);
            return 1;
        }
        PyErr_Format(PyExc_ValueError,
            "Invalid MouseButton value: %ld. Must be 0 (LEFT), 1 (RIGHT), 2 (MIDDLE), "
            "3 (X1) or 4 (X2).", val);
        return 0;
    }

    // Accept string (enum name only)
    if (PyUnicode_Check(arg)) {
        const char* name = PyUnicode_AsUTF8(arg);
        if (!name) {
            return 0;
        }

        for (int i = 0; i < NUM_MOUSE_BUTTON_ENTRIES; i++) {
            if (strcmp(name, mouse_button_table[i].name) == 0) {
                *out_button = static_cast<mcrf::MouseButton>(mouse_button_table[i].value);
                return 1;
            }
        }

        PyErr_Format(PyExc_ValueError,
            "Unknown MouseButton: '%s'. Use MouseButton.LEFT, MouseButton.RIGHT, "
            "MouseButton.MIDDLE, MouseButton.X1, MouseButton.X2.", name);
        return 0;
    }

    PyErr_SetString(PyExc_TypeError,
        "MouseButton must be mcrfpy.MouseButton enum member, string, or int");
    return 0;
}
