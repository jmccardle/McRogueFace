#include "PyKeyboard.h"
#include "McRFPy_Doc.h"
#include "McRFPy_API.h"
#include "GameEngine.h"
#include "PyKey.h"

// #497: modifier state is the one carried by the key event being handled (see
// GameEngine::noteKeyModifiers), not a poll of the hardware.
static const GameEngine::KeyModifiers* current_modifiers()
{
    if (!McRFPy_API::game) {
        PyErr_SetString(PyExc_RuntimeError, "keyboard: the game engine is not running");
        return nullptr;
    }
    return &McRFPy_API::game->keyModifiers();
}

PyObject* PyKeyboard::repr(PyObject* obj)
{
    const auto* m = current_modifiers();
    if (!m) return NULL;

    std::ostringstream ss;
    ss << "<Keyboard shift=" << (m->shift ? "True" : "False")
       << " ctrl=" << (m->ctrl ? "True" : "False")
       << " alt=" << (m->alt ? "True" : "False")
       << " system=" << (m->system ? "True" : "False") << ">";

    std::string repr_str = ss.str();
    return PyUnicode_DecodeUTF8(repr_str.c_str(), repr_str.size(), "replace");
}

PyObject* PyKeyboard::get_shift(PyObject* self, void* closure)
{
    const auto* m = current_modifiers();
    return m ? PyBool_FromLong(m->shift) : NULL;
}

PyObject* PyKeyboard::get_ctrl(PyObject* self, void* closure)
{
    const auto* m = current_modifiers();
    return m ? PyBool_FromLong(m->ctrl) : NULL;
}

PyObject* PyKeyboard::get_alt(PyObject* self, void* closure)
{
    const auto* m = current_modifiers();
    return m ? PyBool_FromLong(m->alt) : NULL;
}

PyObject* PyKeyboard::get_system(PyObject* self, void* closure)
{
    const auto* m = current_modifiers();
    return m ? PyBool_FromLong(m->system) : NULL;
}

static GameEngine* running_game()
{
    if (!McRFPy_API::game) {
        PyErr_SetString(PyExc_RuntimeError, "keyboard: the game engine is not running");
        return nullptr;
    }
    return McRFPy_API::game;
}

PyObject* PyKeyboard::subscript(PyObject* self, PyObject* key)
{
    GameEngine* game = running_game();
    if (!game) return NULL;
    sf::Keyboard::Key k;
    if (!PyKey::from_arg(key, &k)) return NULL;
    if (k == sf::Keyboard::Unknown) {
        PyErr_SetString(PyExc_ValueError, "keyboard[]: Key.UNKNOWN is not a key that can be held");
        return NULL;
    }
    return PyBool_FromLong(game->isKeyHeld(static_cast<int>(k)));
}

PyObject* PyKeyboard::get_pressed(PyObject* self, void* closure)
{
    GameEngine* game = running_game();
    if (!game) return NULL;
    PyObject* set = PyFrozenSet_New(NULL);
    if (!set) return NULL;
    for (int code = 0; code < PyKey::NUM_KEYS; code++) {
        if (!game->isKeyHeld(code)) continue;
        PyObject* member = PyKey::get_enum_member(code);
        if (!member || PySet_Add(set, member) < 0) {
            Py_XDECREF(member);
            Py_DECREF(set);
            return NULL;
        }
        Py_DECREF(member);
    }
    return set;
}

// No mp_ass_subscript: keyboard[k] = x raises TypeError (read-only).
PyMappingMethods PyKeyboard::mapping = {
    .mp_length = NULL,
    .mp_subscript = PyKeyboard::subscript,
    .mp_ass_subscript = NULL,
};

PyGetSetDef PyKeyboard::getsetters[] = {
    {"pressed", (getter)PyKeyboard::get_pressed, NULL,
     MCRF_PROPERTY(pressed, "Every key held right now (frozenset of Key, read-only). Same state as keyboard[key]: built from the key events the game receives, cleared on focus loss and when the ImGui console takes the keyboard."), NULL},
    {"shift", (getter)PyKeyboard::get_shift, NULL,
     MCRF_PROPERTY(shift, "(bool, read-only) True if Shift was held for the key event being handled. Read from the event stream, so it is correct inside on_key, for synthesized events and in headless runs."), NULL},
    {"ctrl", (getter)PyKeyboard::get_ctrl, NULL,
     MCRF_PROPERTY(ctrl, "(bool, read-only) True if Control was held for the key event being handled. See shift."), NULL},
    {"alt", (getter)PyKeyboard::get_alt, NULL,
     MCRF_PROPERTY(alt, "(bool, read-only) True if Alt was held for the key event being handled. See shift."), NULL},
    {"system", (getter)PyKeyboard::get_system, NULL,
     MCRF_PROPERTY(system, "(bool, read-only) True if the System key (Win/Cmd) was held for the key event being handled. See shift."), NULL},
    {NULL}
};
