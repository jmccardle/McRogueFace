#include <stdexcept>
#include <string>
#include "PyKey.h"
#include <sstream>
#include <cstring>
#include <unordered_map>

// Static storage for cached enum class reference
PyObject* PyKey::key_enum_class = nullptr;

// #344 - memoized enum members (int value -> strong ref to Key member).
// Populated lazily; entries live for the interpreter lifetime.
static std::unordered_map<int, PyObject*> key_member_cache;

void PyKey::release_statics() {
    for (auto& [value, member] : key_member_cache) Py_DECREF(member);
    key_member_cache.clear();
    Py_CLEAR(key_enum_class);
}

PyObject* PyKey::get_enum_member(int value) {
    if (!key_enum_class) {
        PyErr_SetString(PyExc_RuntimeError, "Key enum class not initialized");
        return nullptr;
    }
    auto it = key_member_cache.find(value);
    if (it != key_member_cache.end()) {
        Py_INCREF(it->second);
        return it->second;
    }
    // Build once via EnumMeta.__call__, then memoize a strong ref.
    PyObject* member = PyObject_CallFunction(key_enum_class, "i", value);
    if (!member) return nullptr;
    Py_INCREF(member);                    // strong ref held by the cache
    key_member_cache[value] = member;
    return member;                        // caller owns the other ref
}

// Key entries - maps enum name to its value (EngineTypes.h) and legacy string
struct KeyEntry {
    const char* name;       // Python enum name (UPPER_SNAKE_CASE)
    int value;              // Integer value (matches mcrf::Key)
    const char* legacy;     // Legacy string name for backwards compatibility
};

// Complete key table matching the backend's key enum (mcrf::Key)
static const KeyEntry key_table[] = {
    // Letters (mcrf::Key::A = 0 through mcrf::Key::Z = 25)
    {"A", mcrf::Key::A, "A"},
    {"B", mcrf::Key::B, "B"},
    {"C", mcrf::Key::C, "C"},
    {"D", mcrf::Key::D, "D"},
    {"E", mcrf::Key::E, "E"},
    {"F", mcrf::Key::F, "F"},
    {"G", mcrf::Key::G, "G"},
    {"H", mcrf::Key::H, "H"},
    {"I", mcrf::Key::I, "I"},
    {"J", mcrf::Key::J, "J"},
    {"K", mcrf::Key::K, "K"},
    {"L", mcrf::Key::L, "L"},
    {"M", mcrf::Key::M, "M"},
    {"N", mcrf::Key::N, "N"},
    {"O", mcrf::Key::O, "O"},
    {"P", mcrf::Key::P, "P"},
    {"Q", mcrf::Key::Q, "Q"},
    {"R", mcrf::Key::R, "R"},
    {"S", mcrf::Key::S, "S"},
    {"T", mcrf::Key::T, "T"},
    {"U", mcrf::Key::U, "U"},
    {"V", mcrf::Key::V, "V"},
    {"W", mcrf::Key::W, "W"},
    {"X", mcrf::Key::X, "X"},
    {"Y", mcrf::Key::Y, "Y"},
    {"Z", mcrf::Key::Z, "Z"},

    // Number row (mcrf::Key::Num0 = 26 through Num9 = 35)
    {"NUM_0", mcrf::Key::Num0, "Num0"},
    {"NUM_1", mcrf::Key::Num1, "Num1"},
    {"NUM_2", mcrf::Key::Num2, "Num2"},
    {"NUM_3", mcrf::Key::Num3, "Num3"},
    {"NUM_4", mcrf::Key::Num4, "Num4"},
    {"NUM_5", mcrf::Key::Num5, "Num5"},
    {"NUM_6", mcrf::Key::Num6, "Num6"},
    {"NUM_7", mcrf::Key::Num7, "Num7"},
    {"NUM_8", mcrf::Key::Num8, "Num8"},
    {"NUM_9", mcrf::Key::Num9, "Num9"},

    // Control keys
    {"ESCAPE", mcrf::Key::Escape, "Escape"},
    {"LEFT_CONTROL", mcrf::Key::LControl, "LControl"},
    {"LEFT_SHIFT", mcrf::Key::LShift, "LShift"},
    {"LEFT_ALT", mcrf::Key::LAlt, "LAlt"},
    {"LEFT_SYSTEM", mcrf::Key::LSystem, "LSystem"},
    {"RIGHT_CONTROL", mcrf::Key::RControl, "RControl"},
    {"RIGHT_SHIFT", mcrf::Key::RShift, "RShift"},
    {"RIGHT_ALT", mcrf::Key::RAlt, "RAlt"},
    {"RIGHT_SYSTEM", mcrf::Key::RSystem, "RSystem"},
    {"MENU", mcrf::Key::Menu, "Menu"},

    // Punctuation and symbols
    {"LEFT_BRACKET", mcrf::Key::LBracket, "LBracket"},
    {"RIGHT_BRACKET", mcrf::Key::RBracket, "RBracket"},
    {"SEMICOLON", mcrf::Key::Semicolon, "Semicolon"},
    {"COMMA", mcrf::Key::Comma, "Comma"},
    {"PERIOD", mcrf::Key::Period, "Period"},
    {"APOSTROPHE", mcrf::Key::Apostrophe, "Apostrophe"},
    {"SLASH", mcrf::Key::Slash, "Slash"},
    {"BACKSLASH", mcrf::Key::Backslash, "Backslash"},
    {"GRAVE", mcrf::Key::Grave, "Grave"},
    {"EQUAL", mcrf::Key::Equal, "Equal"},
    {"HYPHEN", mcrf::Key::Hyphen, "Hyphen"},

    // Whitespace and editing
    {"SPACE", mcrf::Key::Space, "Space"},
    {"ENTER", mcrf::Key::Enter, "Enter"},
    {"BACKSPACE", mcrf::Key::Backspace, "Backspace"},
    {"TAB", mcrf::Key::Tab, "Tab"},

    // Navigation
    {"PAGE_UP", mcrf::Key::PageUp, "PageUp"},
    {"PAGE_DOWN", mcrf::Key::PageDown, "PageDown"},
    {"END", mcrf::Key::End, "End"},
    {"HOME", mcrf::Key::Home, "Home"},
    {"INSERT", mcrf::Key::Insert, "Insert"},
    {"DELETE", mcrf::Key::Delete, "Delete"},

    // Numpad operators
    {"ADD", mcrf::Key::Add, "Add"},
    {"SUBTRACT", mcrf::Key::Subtract, "Subtract"},
    {"MULTIPLY", mcrf::Key::Multiply, "Multiply"},
    {"DIVIDE", mcrf::Key::Divide, "Divide"},

    // Arrow keys
    {"LEFT", mcrf::Key::Left, "Left"},
    {"RIGHT", mcrf::Key::Right, "Right"},
    {"UP", mcrf::Key::Up, "Up"},
    {"DOWN", mcrf::Key::Down, "Down"},

    // Numpad numbers (mcrf::Key::Numpad0 = 75 through Numpad9 = 84)
    {"NUMPAD_0", mcrf::Key::Numpad0, "Numpad0"},
    {"NUMPAD_1", mcrf::Key::Numpad1, "Numpad1"},
    {"NUMPAD_2", mcrf::Key::Numpad2, "Numpad2"},
    {"NUMPAD_3", mcrf::Key::Numpad3, "Numpad3"},
    {"NUMPAD_4", mcrf::Key::Numpad4, "Numpad4"},
    {"NUMPAD_5", mcrf::Key::Numpad5, "Numpad5"},
    {"NUMPAD_6", mcrf::Key::Numpad6, "Numpad6"},
    {"NUMPAD_7", mcrf::Key::Numpad7, "Numpad7"},
    {"NUMPAD_8", mcrf::Key::Numpad8, "Numpad8"},
    {"NUMPAD_9", mcrf::Key::Numpad9, "Numpad9"},

    // Function keys (mcrf::Key::F1 = 85 through F15 = 99)
    {"F1", mcrf::Key::F1, "F1"},
    {"F2", mcrf::Key::F2, "F2"},
    {"F3", mcrf::Key::F3, "F3"},
    {"F4", mcrf::Key::F4, "F4"},
    {"F5", mcrf::Key::F5, "F5"},
    {"F6", mcrf::Key::F6, "F6"},
    {"F7", mcrf::Key::F7, "F7"},
    {"F8", mcrf::Key::F8, "F8"},
    {"F9", mcrf::Key::F9, "F9"},
    {"F10", mcrf::Key::F10, "F10"},
    {"F11", mcrf::Key::F11, "F11"},
    {"F12", mcrf::Key::F12, "F12"},
    {"F13", mcrf::Key::F13, "F13"},
    {"F14", mcrf::Key::F14, "F14"},
    {"F15", mcrf::Key::F15, "F15"},

    // Misc
    {"PAUSE", mcrf::Key::Pause, "Pause"},

    // Unknown key (for completeness)
    {"UNKNOWN", mcrf::Key::Unknown, "Unknown"},
};

static const int NUM_KEY_ENTRIES = sizeof(key_table) / sizeof(key_table[0]);

const char* PyKey::name_of(int value) {
    for (int i = 0; i < NUM_KEY_ENTRIES; i++) {
        if (key_table[i].value == value) return key_table[i].name;
    }
    throw std::out_of_range("PyKey::name_of: no key with value " + std::to_string(value));
}

mcrf::Key PyKey::from_legacy_string(const char* name) {
    for (int i = 0; i < NUM_KEY_ENTRIES; i++) {
        if (strcmp(key_table[i].legacy, name) == 0 ||
            strcmp(key_table[i].name, name) == 0) {
            return static_cast<mcrf::Key>(key_table[i].value);
        }
    }
    return mcrf::Key::Unknown;
}

PyObject* PyKey::create_enum_class(PyObject* module) {
    // Build the enum definition dynamically from the table
    std::ostringstream code;
    code << "from enum import IntEnum\n\n";

    code << "class Key(IntEnum):\n";
    code << "    \"\"\"Enum representing keyboard keys.\n";
    code << "    \n";
    code << "    A key is named by the character it types in the active keyboard layout (the\n";
    code << "    letter on the key), not by its position, on every platform. The integer values\n";
    code << "    are stable: A = 0 through PAUSE = 100, and UNKNOWN = -1 for any other key.\n";
    code << "    \n";
    code << "    Categories:\n";
    code << "        Letters: A-Z\n";
    code << "        Numbers: NUM_0 through NUM_9 (top row)\n";
    code << "        Numpad: NUMPAD_0 through NUMPAD_9\n";
    code << "        Function: F1 through F15\n";
    code << "        Modifiers: LEFT_SHIFT, RIGHT_SHIFT, LEFT_CONTROL, etc.\n";
    code << "        Navigation: LEFT, RIGHT, UP, DOWN, HOME, END, PAGE_UP, PAGE_DOWN\n";
    code << "        Editing: ENTER, BACKSPACE, DELETE, INSERT, TAB, SPACE\n";
    code << "        Symbols: COMMA, PERIOD, SLASH, SEMICOLON, etc.\n";
    code << "    \"\"\"\n";

    // Add enum members
    for (int i = 0; i < NUM_KEY_ENTRIES; i++) {
        code << "    " << key_table[i].name << " = " << key_table[i].value << "\n";
    }

    code << "\n";
    code << "Key.__hash__ = lambda self: hash(int(self))\n";
    code << "Key.__repr__ = lambda self: f\"{type(self).__name__}.{self.name}\"\n";
    code << "Key.__str__ = lambda self: self.name\n";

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

    // Get the Key class from locals
    PyObject* key_class = PyDict_GetItemString(locals, "Key");
    if (!key_class) {
        PyErr_SetString(PyExc_RuntimeError, "Failed to create Key enum class");
        Py_DECREF(globals);
        Py_DECREF(locals);
        return NULL;
    }

    Py_INCREF(key_class);

    // Cache the reference for fast type checking
    key_enum_class = key_class;
    Py_INCREF(key_enum_class);

    // Add to module
    if (PyModule_AddObject(module, "Key", key_class) < 0) {
        Py_DECREF(key_class);
        Py_DECREF(globals);
        Py_DECREF(locals);
        key_enum_class = nullptr;
        return NULL;
    }

    Py_DECREF(globals);
    Py_DECREF(locals);

    return key_class;
}

int PyKey::from_arg(PyObject* arg, mcrf::Key* out_key) {
    // Accept Key enum member
    if (key_enum_class && PyObject_TypeCheck(arg, (PyTypeObject*)key_enum_class)) {
        PyObject* value = PyObject_GetAttrString(arg, "value");
        if (!value) {
            return 0;
        }
        long val = PyLong_AsLong(value);
        Py_DECREF(value);
        if (val == -1 && PyErr_Occurred()) {
            return 0;
        }
        *out_key = static_cast<mcrf::Key>(val);
        return 1;
    }

    // Accept int
    if (PyLong_Check(arg)) {
        long val = PyLong_AsLong(arg);
        if (val == -1 && PyErr_Occurred()) {
            return 0;
        }
        if (val >= -1 && val < mcrf::Key::KeyCount) {
            *out_key = static_cast<mcrf::Key>(val);
            return 1;
        }
        PyErr_Format(PyExc_ValueError,
            "Invalid Key value: %ld. Must be -1 (Unknown) to %d.", val, mcrf::Key::KeyCount - 1);
        return 0;
    }

    // Accept string (enum name only)
    if (PyUnicode_Check(arg)) {
        const char* name = PyUnicode_AsUTF8(arg);
        if (!name) {
            return 0;
        }

        for (int i = 0; i < NUM_KEY_ENTRIES; i++) {
            if (strcmp(name, key_table[i].name) == 0) {
                *out_key = static_cast<mcrf::Key>(key_table[i].value);
                return 1;
            }
        }

        PyErr_Format(PyExc_ValueError,
            "Unknown Key: '%s'. Use Key enum members (e.g., Key.ESCAPE, Key.A).", name);
        return 0;
    }

    PyErr_SetString(PyExc_TypeError,
        "Key must be mcrfpy.Key enum member, string, or int");
    return 0;
}
