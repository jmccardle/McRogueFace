#include "McRFPy_Automation.h"
#include "Display.h"
#include "PyMouseButton.h"
#include "PyWrap.h"
#include "McRFPy_API.h"
#include "GameEngine.h"
#include "PyPositionHelper.h"
#include "PyVector.h"
#include "McRFPy_Doc.h"
#include "PyWindow.h"   // #732 S5a: the window= argument
#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>
#include <unordered_map>

// #755: the raw event every injector builds, the same struct a window delivers.
using RawType = mcrf::platform::RawEvent::Type;

// #601: the pointer is the engine's (the window's WindowInput::pointer, game coordinates), moved
// by injected and real mouse events alike. (0, 0) before there is an engine.
mcrf::Vector2i McRFPy_Automation::pointerPosition(mcrf::WindowId window) {
    auto engine = McRFPy_API::game;
    if (!engine) return mcrf::Vector2i(0, 0);
    const mcrf::Vector2f p = engine->windowInput(window).pointer;
    return mcrf::Vector2i(static_cast<int>(std::lround(p.x)), static_cast<int>(std::lround(p.y)));
}

// #732 S5a: every automation function takes window=: None (the default) is the main window, a
// mcrfpy.Window is that window. Its events are routed to that window, as a real window's are,
// and positions and sizes are that window's.
bool McRFPy_Automation::windowArg(PyObject* obj, mcrf::WindowId& out) {
    out = 0;
    if (!obj || obj == Py_None) return true;
    if (!PyObject_TypeCheck(obj, &mcrfpydef::PyWindowType)) {
        PyErr_Format(PyExc_TypeError, "window must be a mcrfpy.Window or None, not %.200s",
                     Py_TYPE(obj)->tp_name);
        return false;
    }
    const mcrf::WindowId id = ((PyWindowObject*)obj)->id;
    GameEngine* engine = McRFPy_API::game;
    if (!engine) {
        PyErr_SetString(PyExc_RuntimeError, "Game engine not initialized");
        return false;
    }
    try {
        (void)engine->window(id);
    } catch (const std::logic_error&) {
        PyErr_Format(PyExc_RuntimeError, "Window %u no longer exists", (unsigned)id);
        return false;
    }
    out = id;
    return true;
}

// The window= keyword of a function whose other arguments are parsed elsewhere: taken out of
// `kwargs` into `window_obj` (borrowed); the rest is returned (a new reference, or nullptr for
// none). False with an error set when `kwargs` is not a dict copy-able.
static bool splitWindowKw(PyObject* kwargs, PyObject*& window_obj, mcrf::PyRef& rest) {
    window_obj = Py_None;
    if (!kwargs) return true;
    PyObject* w = PyDict_GetItemString(kwargs, "window");   // borrowed
    if (!w) {
        rest = mcrf::PyRef(Py_NewRef(kwargs));
        return true;
    }
    window_obj = w;
    rest = mcrf::PyRef(PyDict_Copy(kwargs));
    if (!rest) return false;
    if (PyDict_DelItemString(rest.get(), "window") < 0) return false;
    return true;
}

// Helper function to get game engine
GameEngine* McRFPy_Automation::getGameEngine() {
    return McRFPy_API::game;
}

// Sleep helper. The GIL is released meanwhile (#725), so other Python threads run: a caller
// must hold no borrowed reference across it that they could drop.
void McRFPy_Automation::sleep_ms(int milliseconds) {
    Py_BEGIN_ALLOW_THREADS
    std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
    Py_END_ALLOW_THREADS
}

// Convert a key name to its mcrf::Key
mcrf::Key McRFPy_Automation::stringToKey(const std::string& keyName) {
    static const std::unordered_map<std::string, mcrf::Key> keyMap = {
        // Letters
        {"a", mcrf::Key::A}, {"b", mcrf::Key::B}, {"c", mcrf::Key::C},
        {"d", mcrf::Key::D}, {"e", mcrf::Key::E}, {"f", mcrf::Key::F},
        {"g", mcrf::Key::G}, {"h", mcrf::Key::H}, {"i", mcrf::Key::I},
        {"j", mcrf::Key::J}, {"k", mcrf::Key::K}, {"l", mcrf::Key::L},
        {"m", mcrf::Key::M}, {"n", mcrf::Key::N}, {"o", mcrf::Key::O},
        {"p", mcrf::Key::P}, {"q", mcrf::Key::Q}, {"r", mcrf::Key::R},
        {"s", mcrf::Key::S}, {"t", mcrf::Key::T}, {"u", mcrf::Key::U},
        {"v", mcrf::Key::V}, {"w", mcrf::Key::W}, {"x", mcrf::Key::X},
        {"y", mcrf::Key::Y}, {"z", mcrf::Key::Z},

        // Numbers
        {"0", mcrf::Key::Num0}, {"1", mcrf::Key::Num1}, {"2", mcrf::Key::Num2},
        {"3", mcrf::Key::Num3}, {"4", mcrf::Key::Num4}, {"5", mcrf::Key::Num5},
        {"6", mcrf::Key::Num6}, {"7", mcrf::Key::Num7}, {"8", mcrf::Key::Num8},
        {"9", mcrf::Key::Num9},

        // Function keys
        {"f1", mcrf::Key::F1}, {"f2", mcrf::Key::F2}, {"f3", mcrf::Key::F3},
        {"f4", mcrf::Key::F4}, {"f5", mcrf::Key::F5}, {"f6", mcrf::Key::F6},
        {"f7", mcrf::Key::F7}, {"f8", mcrf::Key::F8}, {"f9", mcrf::Key::F9},
        {"f10", mcrf::Key::F10}, {"f11", mcrf::Key::F11}, {"f12", mcrf::Key::F12},
        {"f13", mcrf::Key::F13}, {"f14", mcrf::Key::F14}, {"f15", mcrf::Key::F15},

        // Special keys
        {"escape", mcrf::Key::Escape}, {"esc", mcrf::Key::Escape},
        {"enter", mcrf::Key::Enter}, {"return", mcrf::Key::Enter},
        {"space", mcrf::Key::Space}, {" ", mcrf::Key::Space},
        {"tab", mcrf::Key::Tab}, {"\t", mcrf::Key::Tab},
        {"backspace", mcrf::Key::Backspace},
        {"delete", mcrf::Key::Delete}, {"del", mcrf::Key::Delete},
        {"insert", mcrf::Key::Insert},
        {"home", mcrf::Key::Home},
        {"end", mcrf::Key::End},
        {"pageup", mcrf::Key::PageUp}, {"pgup", mcrf::Key::PageUp},
        {"pagedown", mcrf::Key::PageDown}, {"pgdn", mcrf::Key::PageDown},

        // Arrow keys
        {"left", mcrf::Key::Left},
        {"right", mcrf::Key::Right},
        {"up", mcrf::Key::Up},
        {"down", mcrf::Key::Down},

        // Modifiers
        {"ctrl", mcrf::Key::LControl}, {"ctrlleft", mcrf::Key::LControl},
        {"ctrlright", mcrf::Key::RControl},
        {"alt", mcrf::Key::LAlt}, {"altleft", mcrf::Key::LAlt},
        {"altright", mcrf::Key::RAlt},
        {"shift", mcrf::Key::LShift}, {"shiftleft", mcrf::Key::LShift},
        {"shiftright", mcrf::Key::RShift},
        {"win", mcrf::Key::LSystem}, {"winleft", mcrf::Key::LSystem},
        {"winright", mcrf::Key::RSystem}, {"command", mcrf::Key::LSystem},

        // Punctuation
        {",", mcrf::Key::Comma}, {".", mcrf::Key::Period},
        {"/", mcrf::Key::Slash}, {"\\", mcrf::Key::Backslash},
        {";", mcrf::Key::Semicolon}, {"'", mcrf::Key::Apostrophe},
        {"[", mcrf::Key::LBracket}, {"]", mcrf::Key::RBracket},
        {"-", mcrf::Key::Hyphen}, {"=", mcrf::Key::Equal},
        {"`", mcrf::Key::Grave}, {"grave", mcrf::Key::Grave},

        // Numpad
        {"num0", mcrf::Key::Numpad0}, {"num1", mcrf::Key::Numpad1},
        {"num2", mcrf::Key::Numpad2}, {"num3", mcrf::Key::Numpad3},
        {"num4", mcrf::Key::Numpad4}, {"num5", mcrf::Key::Numpad5},
        {"num6", mcrf::Key::Numpad6}, {"num7", mcrf::Key::Numpad7},
        {"num8", mcrf::Key::Numpad8}, {"num9", mcrf::Key::Numpad9},
        {"add", mcrf::Key::Add}, {"subtract", mcrf::Key::Subtract},
        {"multiply", mcrf::Key::Multiply}, {"divide", mcrf::Key::Divide},

        // Other
        {"pause", mcrf::Key::Pause},
        // No capslock/numlock/scrolllock: mcrf::Key has no such keys (#504). An unknown
        // name returns Unknown and the callers raise ValueError, instead of faking a Ctrl.
    };

    auto it = keyMap.find(keyName);
    if (it != keyMap.end()) {
        return it->second;
    }
    return mcrf::Key::Unknown;
}

// #557: these bindings dispatch input events to Python callbacks synchronously. A callback
// that asked to exit has been recorded, not run to completion; the exit is raised out of the
// binding into the caller's own code (see McRFPy_API::propagatePendingExit).
static PyObject* exitOrNone() {
    if (McRFPy_API::propagatePendingExit()) return NULL;
    Py_RETURN_NONE;
}


// #367 - Inject a window-level event. These carry no coordinates and no button, which
// is why they get their own entry point rather than riding injectMouseEvent.
void McRFPy_Automation::injectWindowEvent(mcrf::platform::RawEvent::Type type, mcrf::WindowId window) {
    auto engine = getGameEngine();
    if (!engine) return;

    mcrf::platform::RawEvent event;
    event.type = type;
    engine->routeEvent(event, /*injected=*/true, window);  // #730: the window's own front door
}

// Inject mouse event into the game engine
void McRFPy_Automation::injectMouseEvent(mcrf::platform::RawEvent::Type type, int x, int y, mcrf::MouseButton button, float scrollDelta, bool horizontal, mcrf::WindowId window) {
    auto engine = getGameEngine();
    if (!engine) return;

    // x, y are game coordinates (#601): routeEvent(injected) uses them as they are, and
    // they become the engine's pointer position (#317: on both axes, the wheel's too).
    mcrf::platform::RawEvent event;
    event.type = type;
    event.pos = mcrf::Vector2i(x, y);
    if (type == mcrf::platform::RawEvent::Type::MouseButtonPressed ||
        type == mcrf::platform::RawEvent::Type::MouseButtonReleased)
        event.button = button;
    if (type == mcrf::platform::RawEvent::Type::MouseWheelScrolled) {
        event.delta = scrollDelta;      // #317: scroll amount is its own arg
        event.horizontal = horizontal;  // #548
    }

    engine->routeEvent(event, /*injected=*/true, window);  // #730
}

// Inject keyboard event into the game engine
void McRFPy_Automation::injectKeyEvent(mcrf::platform::RawEvent::Type type, mcrf::Key key, mcrf::WindowId window) {
    auto engine = getGameEngine();
    if (!engine) return;

    mcrf::platform::RawEvent event;
    event.type = type;

    if (type == RawType::KeyPressed || type == RawType::KeyReleased) {
        // #497: a synthesized event never touches the hardware, so its modifiers are the
        // modifier keys the window's key stream holds (#730: the engine's held set, which a
        // focus loss forgets). As with a real keyboard, the modifier's own press already
        // counts and its release does not.
        const auto& keys_held = engine->windowInput(window).keys_held;
        auto held = [&](mcrf::Key k) {
            return k == key ? type == RawType::KeyPressed : static_cast<bool>(keys_held[k]);
        };
        event.key = key;
        event.mods.shift = held(mcrf::Key::LShift) || held(mcrf::Key::RShift);
        event.mods.ctrl = held(mcrf::Key::LControl) || held(mcrf::Key::RControl);
        event.mods.alt = held(mcrf::Key::LAlt) || held(mcrf::Key::RAlt);
        event.mods.system = held(mcrf::Key::LSystem) || held(mcrf::Key::RSystem);
    }

    engine->routeEvent(event, /*injected=*/true, window);  // #730; dev hotkeys filtered as for a window (#496)
}

// #495 - Inject a typed code point (RawEvent TextEntered -> scene.on_text).
void McRFPy_Automation::injectTextEvent(uint32_t codepoint, mcrf::WindowId window) {
    auto engine = getGameEngine();
    if (!engine) return;

    mcrf::platform::RawEvent event;
    event.type = RawType::TextEntered;
    event.codepoint = codepoint;
    engine->routeEvent(event, /*injected=*/true, window);  // #730; the console owns the keyboard while open (#496)
}

// #495 - Text is what on_text receives: a Unicode scalar that is not a control character
// (Enter, Tab, Backspace, Escape, DEL and C1 are keys, delivered to on_key only).
bool McRFPy_Automation::isTypeable(Py_UCS4 ch) {
    if (ch < 0x20 || (ch >= 0x7F && ch <= 0x9F)) return false;
    if (ch >= 0xD800 && ch <= 0xDFFF) return false;
    return ch <= 0x10FFFF;
}

// #433 - typewrite() simulates key presses, so each character maps to the key that
// types it on a US layout, with Shift for uppercase and shifted symbols. As a keyboard
// does, a character that types text also delivers it (#495) between press and release.
bool McRFPy_Automation::charToKeyStroke(Py_UCS4 ch, mcrf::Key* key, bool* shift) {
    *shift = false;
    if (ch >= 'a' && ch <= 'z') { *key = static_cast<mcrf::Key>(mcrf::Key::A + (ch - 'a')); return true; }
    if (ch >= 'A' && ch <= 'Z') { *key = static_cast<mcrf::Key>(mcrf::Key::A + (ch - 'A')); *shift = true; return true; }
    if (ch >= '0' && ch <= '9') { *key = static_cast<mcrf::Key>(mcrf::Key::Num0 + (ch - '0')); return true; }

    struct Stroke { Py_UCS4 ch; mcrf::Key key; bool shift; };
    static const Stroke strokes[] = {
        {' ', mcrf::Key::Space, false}, {'\n', mcrf::Key::Enter, false},
        {'\t', mcrf::Key::Tab, false},
        {',', mcrf::Key::Comma, false}, {'<', mcrf::Key::Comma, true},
        {'.', mcrf::Key::Period, false}, {'>', mcrf::Key::Period, true},
        {'/', mcrf::Key::Slash, false}, {'?', mcrf::Key::Slash, true},
        {';', mcrf::Key::Semicolon, false}, {':', mcrf::Key::Semicolon, true},
        {'\'', mcrf::Key::Apostrophe, false}, {'"', mcrf::Key::Apostrophe, true},
        {'[', mcrf::Key::LBracket, false}, {'{', mcrf::Key::LBracket, true},
        {']', mcrf::Key::RBracket, false}, {'}', mcrf::Key::RBracket, true},
        {'\\', mcrf::Key::Backslash, false}, {'|', mcrf::Key::Backslash, true},
        {'-', mcrf::Key::Hyphen, false}, {'_', mcrf::Key::Hyphen, true},
        {'=', mcrf::Key::Equal, false}, {'+', mcrf::Key::Equal, true},
        {'`', mcrf::Key::Grave, false}, {'~', mcrf::Key::Grave, true},
        {')', mcrf::Key::Num0, true}, {'!', mcrf::Key::Num1, true},
        {'@', mcrf::Key::Num2, true}, {'#', mcrf::Key::Num3, true},
        {'$', mcrf::Key::Num4, true}, {'%', mcrf::Key::Num5, true},
        {'^', mcrf::Key::Num6, true}, {'&', mcrf::Key::Num7, true},
        {'*', mcrf::Key::Num8, true}, {'(', mcrf::Key::Num9, true},
    };
    for (const auto& s : strokes) {
        if (s.ch == ch) { *key = s.key; *shift = s.shift; return true; }
    }
    return false;
}

// Screenshot implementation. #568: draw, then capture -- GameEngine::captureFrame() renders
// the current state on demand, wherever this is called (inside a callback or not).
PyObject* McRFPy_Automation::_screenshot(PyObject* self, PyObject* args, PyObject* kwargs) {
    static const char* kwlist[] = {"filename", "window", NULL};
    const char* filename;
    PyObject* window_obj = Py_None;
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "s|$O", const_cast<char**>(kwlist),
                                     &filename, &window_obj)) {
        return NULL;
    }
    mcrf::WindowId window;
    if (!windowArg(window_obj, window)) return NULL;

    auto engine = getGameEngine();
    if (!engine) {
        PyErr_SetString(PyExc_RuntimeError, "Game engine not initialized");
        return NULL;
    }

    // #451: a headless render target is created on first use, which needs a display
    if (!mcrf::require_display_py("automation.screenshot()")) return NULL;
    mcrf::Image image;
    if (!engine->captureFrame(engine->window(window), image)) return NULL;
    std::string why;
    if (image.saveToFile(filename, &why)) {
        Py_RETURN_TRUE;
    }
    // A save that fails returns False (pinned by validate_screenshot_test.py); the reason goes
    // to stderr, as SFML's encoder reported it before #755.
    std::cerr << "Failed to save image \"" << filename << "\": " << why << std::endl;
    Py_RETURN_FALSE;
}

// Get current mouse position - returns Vector object
PyObject* McRFPy_Automation::_position(PyObject* self, PyObject* args, PyObject* kwargs) {
    static const char* kwlist[] = {"window", NULL};
    PyObject* window_obj = Py_None;
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|$O", const_cast<char**>(kwlist), &window_obj))
        return NULL;
    mcrf::WindowId window;
    if (!windowArg(window_obj, window)) return NULL;
    // #601: game coordinates in every mode -- where the last mouse event (injected or real)
    // put the pointer. Windowed, this used to be the hardware cursor in window pixels, so
    // click()/scroll() without a position, moveRel() and dragTo() started from there.
    const mcrf::Vector2i p = pointerPosition(window);
    return PyObject_CallFunction((PyObject*)&mcrfpydef::PyVectorType, "ff", (float)p.x, (float)p.y);
}

// Get screen size - returns Vector object
PyObject* McRFPy_Automation::_size(PyObject* self, PyObject* args, PyObject* kwargs) {
    static const char* kwlist[] = {"window", NULL};
    PyObject* window_obj = Py_None;
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|$O", const_cast<char**>(kwlist), &window_obj))
        return NULL;
    mcrf::WindowId window;
    if (!windowArg(window_obj, window)) return NULL;
    auto engine = getGameEngine();
    if (!engine) {
        return PyObject_CallFunction((PyObject*)&mcrfpydef::PyVectorType, "ff", 1024.0f, 768.0f);  // Default size
    }

    mcrf::Vector2u size = engine->window(window).renderSize();
    return PyObject_CallFunction((PyObject*)&mcrfpydef::PyVectorType, "ff", (float)size.x, (float)size.y);
}

// Check if coordinates are on screen - accepts onScreen(x, y) or onScreen(pos)
PyObject* McRFPy_Automation::_onScreen(PyObject* self, PyObject* args, PyObject* kwargs) {
    PyObject* window_obj;
    mcrf::PyRef rest;
    if (!splitWindowKw(kwargs, window_obj, rest)) return NULL;
    mcrf::WindowId window;
    if (!windowArg(window_obj, window)) return NULL;
    int x, y;
    if (!PyPosition_ParseInt(args, rest.get(), &x, &y)) {
        return NULL;
    }

    auto engine = getGameEngine();
    if (!engine) {
        Py_RETURN_FALSE;
    }

    mcrf::Vector2u size = engine->window(window).renderSize();
    if (x >= 0 && x < (int)size.x && y >= 0 && y < (int)size.y) {
        Py_RETURN_TRUE;
    } else {
        Py_RETURN_FALSE;
    }
}

// Move mouse to position - accepts moveTo(pos, duration)
PyObject* McRFPy_Automation::_moveTo(PyObject* self, PyObject* args, PyObject* kwargs) {
    if (McRFPy_API::propagatePendingExit()) return NULL;  // #557: nothing after an exit request
    static const char* kwlist[] = {"pos", "duration", "window", NULL};
    PyObject* pos_obj;
    float duration = 0.0f;
    PyObject* window_obj = Py_None;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O|f$O", const_cast<char**>(kwlist),
                                     &pos_obj, &duration, &window_obj)) {
        return NULL;
    }
    mcrf::WindowId window;
    if (!windowArg(window_obj, window)) return NULL;

    int x, y;
    if (!PyPosition_FromObjectInt(pos_obj, &x, &y)) {
        return NULL;
    }

    // TODO: Implement smooth movement with duration
    injectMouseEvent(RawType::MouseMoved, x, y, mcrf::MouseButton::Left, 0.0f, false, window);

    if (duration > 0) {
        sleep_ms(static_cast<int>(duration * 1000));
    }

    return exitOrNone();
}

// #363 - Simulate the cursor leaving the window. RawEvent MouseLeft carries no
// coordinates, so this takes none; the engine reports the last known position to the
// exit callbacks it fires. The simulated position is deliberately NOT moved -- the
// cursor is outside the window, not at some new point inside it.
PyObject* McRFPy_Automation::_mouseLeave(PyObject* self, PyObject* args, PyObject* kwargs) {
    if (McRFPy_API::propagatePendingExit()) return NULL;  // #557: nothing after an exit request
    static const char* kwlist[] = {"window", NULL};
    PyObject* window_obj = Py_None;
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|$O", const_cast<char**>(kwlist), &window_obj))
        return NULL;
    mcrf::WindowId window;
    if (!windowArg(window_obj, window)) return NULL;
    const mcrf::Vector2i p = pointerPosition(window);
    injectMouseEvent(RawType::MouseLeft, p.x, p.y, mcrf::MouseButton::Left, 0.0f, false, window);
    return exitOrNone();
}

// #367 - Simulate the window losing focus (alt-tab). Like a window-leave, this clears
// all hover state: an unfocused window receives no MouseMoved, so any drawable still
// marked hovered would stay lit indefinitely. The simulated cursor position is left
// alone -- focus and pointer location are independent, and the pointer has not moved.
PyObject* McRFPy_Automation::_loseFocus(PyObject* self, PyObject* args, PyObject* kwargs) {
    if (McRFPy_API::propagatePendingExit()) return NULL;  // #557: nothing after an exit request
    static const char* kwlist[] = {"window", NULL};
    PyObject* window_obj = Py_None;
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|$O", const_cast<char**>(kwlist), &window_obj))
        return NULL;
    mcrf::WindowId window;
    if (!windowArg(window_obj, window)) return NULL;
    injectWindowEvent(RawType::FocusLost, window);
    return exitOrNone();
}

// #591 - Simulate the window gaining focus. Restores no hover: that waits for the next
// mouse movement, as it does for a real window.
PyObject* McRFPy_Automation::_gainFocus(PyObject* self, PyObject* args, PyObject* kwargs) {
    if (McRFPy_API::propagatePendingExit()) return NULL;  // #557: nothing after an exit request
    static const char* kwlist[] = {"window", NULL};
    PyObject* window_obj = Py_None;
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|$O", const_cast<char**>(kwlist), &window_obj))
        return NULL;
    mcrf::WindowId window;
    if (!windowArg(window_obj, window)) return NULL;
    injectWindowEvent(RawType::FocusGained, window);
    return exitOrNone();
}

// Move mouse relative - accepts moveRel(offset, duration)
PyObject* McRFPy_Automation::_moveRel(PyObject* self, PyObject* args, PyObject* kwargs) {
    if (McRFPy_API::propagatePendingExit()) return NULL;  // #557: nothing after an exit request
    static const char* kwlist[] = {"offset", "duration", "window", NULL};
    PyObject* offset_obj;
    float duration = 0.0f;
    PyObject* window_obj = Py_None;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O|f$O", const_cast<char**>(kwlist),
                                     &offset_obj, &duration, &window_obj)) {
        return NULL;
    }
    mcrf::WindowId window;
    if (!windowArg(window_obj, window)) return NULL;

    int xOffset, yOffset;
    if (!PyPosition_FromObjectInt(offset_obj, &xOffset, &yOffset)) {
        return NULL;
    }

    // The window's current pointer position
    const mcrf::Vector2i current = pointerPosition(window);
    const int currentX = current.x, currentY = current.y;

    // Move to new position
    injectMouseEvent(RawType::MouseMoved, currentX + xOffset, currentY + yOffset,
                     mcrf::MouseButton::Left, 0.0f, false, window);

    if (duration > 0) {
        sleep_ms(static_cast<int>(duration * 1000));
    }

    return exitOrNone();
}

// Click implementation - accepts click(pos, clicks, interval, button) or click() for current position
PyObject* McRFPy_Automation::_click(PyObject* self, PyObject* args, PyObject* kwargs) {
    if (McRFPy_API::propagatePendingExit()) return NULL;  // #557: nothing after an exit request
    static const char* kwlist[] = {"pos", "clicks", "interval", "button", "window", NULL};
    PyObject* pos_obj = Py_None;
    int clicks = 1;
    float interval = 0.0f;
    const char* button = "left";
    PyObject* window_obj = Py_None;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|Oifs$O", const_cast<char**>(kwlist),
                                     &pos_obj, &clicks, &interval, &button, &window_obj)) {
        return NULL;
    }
    mcrf::WindowId window;
    if (!windowArg(window_obj, window)) return NULL;

    int x, y;

    // If no position specified or None, use the window's current position
    if (pos_obj == Py_None) {
        const mcrf::Vector2i p = pointerPosition(window);
        x = p.x;
        y = p.y;
    } else {
        if (!PyPosition_FromObjectInt(pos_obj, &x, &y)) {
            return NULL;
        }
    }

    // #428: shared table; an unknown name raises instead of clicking LEFT
    mcrf::MouseButton sfButton;
    if (!PyMouseButton::button_from_action_name(button, &sfButton)) return NULL;

    // Move to position first
    injectMouseEvent(RawType::MouseMoved, x, y, mcrf::MouseButton::Left, 0.0f, false, window);

    // Perform clicks
    for (int i = 0; i < clicks; i++) {
        if (i > 0 && interval > 0) {
            sleep_ms(static_cast<int>(interval * 1000));
        }

        injectMouseEvent(RawType::MouseButtonPressed, x, y, sfButton, 0.0f, false, window);
        sleep_ms(10);  // Small delay between press and release
        injectMouseEvent(RawType::MouseButtonReleased, x, y, sfButton, 0.0f, false, window);
    }

    return exitOrNone();
}

// Right click - accepts rightClick(pos) or rightClick() for current position
PyObject* McRFPy_Automation::_rightClick(PyObject* self, PyObject* args, PyObject* kwargs) {
    if (McRFPy_API::propagatePendingExit()) return NULL;  // #557: nothing after an exit request
    static const char* kwlist[] = {"pos", "window", NULL};
    PyObject* pos_obj = Py_None;
    PyObject* window_obj = Py_None;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|O$O", const_cast<char**>(kwlist), &pos_obj,
                                     &window_obj)) {
        return NULL;
    }

    // Build new args with button="right"
    PyObject* newKwargs = PyDict_New();
    if (mcrf::dict_steal(newKwargs, "button", PyUnicode_FromString("right")) < 0) { Py_DECREF(newKwargs); return NULL; }
    if (pos_obj != Py_None) {
        PyDict_SetItemString(newKwargs, "pos", pos_obj);
    }
    if (PyDict_SetItemString(newKwargs, "window", window_obj) < 0) { Py_DECREF(newKwargs); return NULL; }

    PyObject* result = _click(self, mcrf::PyRef(PyTuple_New(0)).get(), newKwargs);
    Py_DECREF(newKwargs);
    return result;
}

// Double click - accepts doubleClick(pos) or doubleClick() for current position
PyObject* McRFPy_Automation::_doubleClick(PyObject* self, PyObject* args, PyObject* kwargs) {
    if (McRFPy_API::propagatePendingExit()) return NULL;  // #557: nothing after an exit request
    static const char* kwlist[] = {"pos", "window", NULL};
    PyObject* pos_obj = Py_None;
    PyObject* window_obj = Py_None;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|O$O", const_cast<char**>(kwlist), &pos_obj,
                                     &window_obj)) {
        return NULL;
    }

    PyObject* newKwargs = PyDict_New();
    if (mcrf::dict_steal(newKwargs, "clicks", PyLong_FromLong(2)) < 0) { Py_DECREF(newKwargs); return NULL; }
    if (mcrf::dict_steal(newKwargs, "interval", PyFloat_FromDouble(0.1)) < 0) { Py_DECREF(newKwargs); return NULL; }
    if (pos_obj != Py_None) {
        PyDict_SetItemString(newKwargs, "pos", pos_obj);
    }
    if (PyDict_SetItemString(newKwargs, "window", window_obj) < 0) { Py_DECREF(newKwargs); return NULL; }

    PyObject* result = _click(self, mcrf::PyRef(PyTuple_New(0)).get(), newKwargs);
    Py_DECREF(newKwargs);
    return result;
}

// Type text
PyObject* McRFPy_Automation::_typewrite(PyObject* self, PyObject* args, PyObject* kwargs) {
    if (McRFPy_API::propagatePendingExit()) return NULL;  // #557: nothing after an exit request
    static const char* kwlist[] = {"message", "interval", "window", NULL};
    PyObject* message;
    float interval = 0.0f;
    PyObject* window_obj = Py_None;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "U|f$O", const_cast<char**>(kwlist),
                                     &message, &interval, &window_obj)) {
        return NULL;
    }
    mcrf::WindowId window;
    if (!windowArg(window_obj, window)) return NULL;

    // #433: resolve every character before sending anything, so a string with an
    // untypeable character fails whole instead of half-typed.
    struct KeyStroke { mcrf::Key key; bool shift; Py_UCS4 ch; };
    std::vector<KeyStroke> strokes;
    Py_ssize_t len = PyUnicode_GET_LENGTH(message);
    strokes.reserve(len);
    for (Py_ssize_t i = 0; i < len; i++) {
        Py_UCS4 ch = PyUnicode_READ_CHAR(message, i);
        KeyStroke s;
        s.ch = ch;
        if (!charToKeyStroke(ch, &s.key, &s.shift)) {
            PyObject* one = PyUnicode_FromOrdinal(ch);
            if (one) {
                PyErr_Format(PyExc_ValueError,
                             "typewrite(): no key types %R (index %zd); use keyDown()/hotkey() "
                             "for keys that are not characters", one, i);
                Py_DECREF(one);
            }
            return NULL;
        }
        strokes.push_back(s);
    }

    for (size_t i = 0; i < strokes.size(); i++) {
        if (i > 0 && interval > 0) {
            sleep_ms(static_cast<int>(interval * 1000));
        }
        const KeyStroke& s = strokes[i];
        if (s.shift) injectKeyEvent(RawType::KeyPressed, mcrf::Key::LShift, window);
        injectKeyEvent(RawType::KeyPressed, s.key, window);
        if (isTypeable(s.ch)) injectTextEvent(s.ch, window);
        injectKeyEvent(RawType::KeyReleased, s.key, window);
        if (s.shift) injectKeyEvent(RawType::KeyReleased, mcrf::Key::LShift, window);
    }

    return exitOrNone();
}

// #495 - Type text without keys: layout-, dead-key- and IME-produced characters that no
// US key stroke can express. Delivered to on_text only, one call per code point.
PyObject* McRFPy_Automation::_typeText(PyObject* self, PyObject* args, PyObject* kwargs) {
    if (McRFPy_API::propagatePendingExit()) return NULL;  // #557: nothing after an exit request
    static const char* kwlist[] = {"text", "window", NULL};
    PyObject* message;
    PyObject* window_obj = Py_None;
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "U|$O", const_cast<char**>(kwlist),
                                     &message, &window_obj)) {
        return NULL;
    }
    mcrf::WindowId window;
    if (!windowArg(window_obj, window)) return NULL;

    // Validate the whole string before sending any of it.
    Py_ssize_t len = PyUnicode_GET_LENGTH(message);
    for (Py_ssize_t i = 0; i < len; i++) {
        Py_UCS4 ch = PyUnicode_READ_CHAR(message, i);
        if (!isTypeable(ch)) {
            PyErr_Format(PyExc_ValueError,
                         "typeText(): U+%04X (index %zd) is not text; control characters are "
                         "keys, use keyDown()/keyUp()", (unsigned)ch, i);
            return NULL;
        }
    }
    for (Py_ssize_t i = 0; i < len; i++) {
        injectTextEvent(PyUnicode_READ_CHAR(message, i), window);
    }
    return exitOrNone();
}

// Press and hold key
PyObject* McRFPy_Automation::_keyDown(PyObject* self, PyObject* args, PyObject* kwargs) {
    if (McRFPy_API::propagatePendingExit()) return NULL;  // #557: nothing after an exit request
    static const char* kwlist[] = {"key", "window", NULL};
    const char* keyName;
    PyObject* window_obj = Py_None;
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "s|$O", const_cast<char**>(kwlist),
                                     &keyName, &window_obj)) {
        return NULL;
    }
    mcrf::WindowId window;
    if (!windowArg(window_obj, window)) return NULL;

    mcrf::Key key = stringToKey(keyName);
    if (key == mcrf::Key::Unknown) {
        PyErr_Format(PyExc_ValueError, "Unknown key: %s", keyName);
        return NULL;
    }

    injectKeyEvent(RawType::KeyPressed, key, window);
    return exitOrNone();
}

// Release key
PyObject* McRFPy_Automation::_keyUp(PyObject* self, PyObject* args, PyObject* kwargs) {
    if (McRFPy_API::propagatePendingExit()) return NULL;  // #557: nothing after an exit request
    static const char* kwlist[] = {"key", "window", NULL};
    const char* keyName;
    PyObject* window_obj = Py_None;
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "s|$O", const_cast<char**>(kwlist),
                                     &keyName, &window_obj)) {
        return NULL;
    }
    mcrf::WindowId window;
    if (!windowArg(window_obj, window)) return NULL;

    mcrf::Key key = stringToKey(keyName);
    if (key == mcrf::Key::Unknown) {
        PyErr_Format(PyExc_ValueError, "Unknown key: %s", keyName);
        return NULL;
    }

    injectKeyEvent(RawType::KeyReleased, key, window);
    return exitOrNone();
}

// Hotkey combination
PyObject* McRFPy_Automation::_hotkey(PyObject* self, PyObject* args, PyObject* kwargs) {
    if (McRFPy_API::propagatePendingExit()) return NULL;  // #557: nothing after an exit request
    // hotkey(*keys, window=None): window is the only keyword.
    PyObject* window_obj = Py_None;
    if (kwargs) {
        PyObject* k;
        PyObject* v;
        Py_ssize_t at = 0;
        while (PyDict_Next(kwargs, &at, &k, &v)) {
            if (PyUnicode_Check(k) && PyUnicode_CompareWithASCIIString(k, "window") == 0) {
                window_obj = v;
            } else {
                PyErr_Format(PyExc_TypeError, "hotkey() got an unexpected keyword argument %R", k);
                return NULL;
            }
        }
    }
    mcrf::WindowId window;
    if (!windowArg(window_obj, window)) return NULL;
    // Get all keys as separate arguments
    Py_ssize_t numKeys = PyTuple_Size(args);
    if (numKeys == 0) {
        PyErr_SetString(PyExc_ValueError, "hotkey() requires at least one key");
        return NULL;
    }

    // #506: resolve every key before pressing any, so a bad name raises with nothing held.
    std::vector<mcrf::Key> keys;
    keys.reserve(numKeys);
    for (Py_ssize_t i = 0; i < numKeys; i++) {
        PyObject* keyObj = PyTuple_GetItem(args, i);
        const char* keyName = PyUnicode_AsUTF8(keyObj);
        if (!keyName) {
            return NULL;
        }

        mcrf::Key key = stringToKey(keyName);
        if (key == mcrf::Key::Unknown) {
            PyErr_Format(PyExc_ValueError, "Unknown key: %s", keyName);
            return NULL;
        }
        keys.push_back(key);
    }

    // Press all keys
    for (mcrf::Key key : keys) {
        injectKeyEvent(RawType::KeyPressed, key, window);
        sleep_ms(10);  // Small delay between key presses
    }

    // Release all keys in reverse order
    for (auto it = keys.rbegin(); it != keys.rend(); ++it) {
        injectKeyEvent(RawType::KeyReleased, *it, window);
        sleep_ms(10);
    }

    return exitOrNone();
}

// Scroll wheel - accepts scroll(clicks, pos) or scroll(clicks) for current position
PyObject* McRFPy_Automation::_scroll(PyObject* self, PyObject* args, PyObject* kwargs) {
    if (McRFPy_API::propagatePendingExit()) return NULL;  // #557: nothing after an exit request
    static const char* kwlist[] = {"clicks", "pos", "horizontal", "window", NULL};
    int clicks;
    PyObject* pos_obj = Py_None;
    int horizontal = 0;  // #548
    PyObject* window_obj = Py_None;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "i|Op$O", const_cast<char**>(kwlist),
                                     &clicks, &pos_obj, &horizontal, &window_obj)) {
        return NULL;
    }
    mcrf::WindowId window;
    if (!windowArg(window_obj, window)) return NULL;

    int x, y;

    // If no position specified or None, use the window's current position
    if (pos_obj == Py_None) {
        const mcrf::Vector2i p = pointerPosition(window);
        x = p.x;
        y = p.y;
    } else {
        if (!PyPosition_FromObjectInt(pos_obj, &x, &y)) {
            return NULL;
        }
    }

    // #432: dispatch hit-tests at the simulated mouse position, so move there first,
    // exactly as click(pos) does. Without this the scroll landed under the cursor.
    injectMouseEvent(RawType::MouseMoved, x, y, mcrf::MouseButton::Left, 0.0f, false, window);

    // Inject scroll event (#317: forward the resolved x/y position; clicks is
    // the scroll delta, passed via its own argument). #730: on_scroll's delta is (0, clicks), or
    // (clicks, 0) horizontally: positive is right, as RawEvent's is.
    injectMouseEvent(RawType::MouseWheelScrolled, x, y, mcrf::MouseButton::Left,
                     static_cast<float>(clicks), horizontal != 0, window);

    return exitOrNone();
}

// Other click types using the main click function - accepts middleClick(pos) or middleClick()
PyObject* McRFPy_Automation::_middleClick(PyObject* self, PyObject* args, PyObject* kwargs) {
    if (McRFPy_API::propagatePendingExit()) return NULL;  // #557: nothing after an exit request
    static const char* kwlist[] = {"pos", "window", NULL};
    PyObject* pos_obj = Py_None;
    PyObject* window_obj = Py_None;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|O$O", const_cast<char**>(kwlist), &pos_obj,
                                     &window_obj)) {
        return NULL;
    }

    PyObject* newKwargs = PyDict_New();
    if (mcrf::dict_steal(newKwargs, "button", PyUnicode_FromString("middle")) < 0) { Py_DECREF(newKwargs); return NULL; }
    if (pos_obj != Py_None) {
        PyDict_SetItemString(newKwargs, "pos", pos_obj);
    }
    if (PyDict_SetItemString(newKwargs, "window", window_obj) < 0) { Py_DECREF(newKwargs); return NULL; }

    PyObject* result = _click(self, mcrf::PyRef(PyTuple_New(0)).get(), newKwargs);
    Py_DECREF(newKwargs);
    return result;
}

// Triple click - accepts tripleClick(pos) or tripleClick()
PyObject* McRFPy_Automation::_tripleClick(PyObject* self, PyObject* args, PyObject* kwargs) {
    if (McRFPy_API::propagatePendingExit()) return NULL;  // #557: nothing after an exit request
    static const char* kwlist[] = {"pos", "window", NULL};
    PyObject* pos_obj = Py_None;
    PyObject* window_obj = Py_None;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|O$O", const_cast<char**>(kwlist), &pos_obj,
                                     &window_obj)) {
        return NULL;
    }

    PyObject* newKwargs = PyDict_New();
    if (mcrf::dict_steal(newKwargs, "clicks", PyLong_FromLong(3)) < 0) { Py_DECREF(newKwargs); return NULL; }
    if (mcrf::dict_steal(newKwargs, "interval", PyFloat_FromDouble(0.1)) < 0) { Py_DECREF(newKwargs); return NULL; }
    if (pos_obj != Py_None) {
        PyDict_SetItemString(newKwargs, "pos", pos_obj);
    }
    if (PyDict_SetItemString(newKwargs, "window", window_obj) < 0) { Py_DECREF(newKwargs); return NULL; }

    PyObject* result = _click(self, mcrf::PyRef(PyTuple_New(0)).get(), newKwargs);
    Py_DECREF(newKwargs);
    return result;
}

// Mouse button press/release - accepts mouseDown(pos, button) or mouseDown() for current position
PyObject* McRFPy_Automation::_mouseDown(PyObject* self, PyObject* args, PyObject* kwargs) {
    if (McRFPy_API::propagatePendingExit()) return NULL;  // #557: nothing after an exit request
    static const char* kwlist[] = {"pos", "button", "window", NULL};
    PyObject* pos_obj = Py_None;
    const char* button = "left";
    PyObject* window_obj = Py_None;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|Os$O", const_cast<char**>(kwlist),
                                     &pos_obj, &button, &window_obj)) {
        return NULL;
    }
    mcrf::WindowId window;
    if (!windowArg(window_obj, window)) return NULL;

    int x, y;

    // If no position specified or None, use the window's current position
    if (pos_obj == Py_None) {
        const mcrf::Vector2i p = pointerPosition(window);
        x = p.x;
        y = p.y;
    } else {
        if (!PyPosition_FromObjectInt(pos_obj, &x, &y)) {
            return NULL;
        }
    }

    // #428: shared table; an unknown name raises instead of clicking LEFT
    mcrf::MouseButton sfButton;
    if (!PyMouseButton::button_from_action_name(button, &sfButton)) return NULL;

    injectMouseEvent(RawType::MouseButtonPressed, x, y, sfButton, 0.0f, false, window);
    return exitOrNone();
}

// Mouse up - accepts mouseUp(pos, button) or mouseUp() for current position
PyObject* McRFPy_Automation::_mouseUp(PyObject* self, PyObject* args, PyObject* kwargs) {
    if (McRFPy_API::propagatePendingExit()) return NULL;  // #557: nothing after an exit request
    static const char* kwlist[] = {"pos", "button", "window", NULL};
    PyObject* pos_obj = Py_None;
    const char* button = "left";
    PyObject* window_obj = Py_None;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|Os$O", const_cast<char**>(kwlist),
                                     &pos_obj, &button, &window_obj)) {
        return NULL;
    }
    mcrf::WindowId window;
    if (!windowArg(window_obj, window)) return NULL;

    int x, y;

    // If no position specified or None, use the window's current position
    if (pos_obj == Py_None) {
        const mcrf::Vector2i p = pointerPosition(window);
        x = p.x;
        y = p.y;
    } else {
        if (!PyPosition_FromObjectInt(pos_obj, &x, &y)) {
            return NULL;
        }
    }

    // #428: shared table; an unknown name raises instead of clicking LEFT
    mcrf::MouseButton sfButton;
    if (!PyMouseButton::button_from_action_name(button, &sfButton)) return NULL;

    injectMouseEvent(RawType::MouseButtonReleased, x, y, sfButton, 0.0f, false, window);
    return exitOrNone();
}

// Drag operations - accepts dragTo(pos, duration, button)
PyObject* McRFPy_Automation::_dragTo(PyObject* self, PyObject* args, PyObject* kwargs) {
    if (McRFPy_API::propagatePendingExit()) return NULL;  // #557: nothing after an exit request
    static const char* kwlist[] = {"pos", "duration", "button", "window", NULL};
    PyObject* pos_obj;
    float duration = 0.0f;
    const char* button = "left";
    PyObject* window_obj = Py_None;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O|fs$O", const_cast<char**>(kwlist),
                                     &pos_obj, &duration, &button, &window_obj)) {
        return NULL;
    }
    mcrf::WindowId window;
    if (!windowArg(window_obj, window)) return NULL;

    int x, y;
    if (!PyPosition_FromObjectInt(pos_obj, &x, &y)) {
        return NULL;
    }

    // Get current position
    const mcrf::Vector2i start = pointerPosition(window);
    const int startX = start.x, startY = start.y;

    // Mouse down at current position - create position tuple for the call
    PyObject* startPosObj = Py_BuildValue("(ii)", startX, startY);
    PyObject* downKwargs = PyDict_New();
    if (mcrf::dict_steal(downKwargs, "pos", startPosObj) < 0) { Py_XDECREF(downKwargs); return NULL; }
    if (mcrf::dict_steal(downKwargs, "button", PyUnicode_FromString(button)) < 0) { Py_DECREF(downKwargs); return NULL; }
    if (PyDict_SetItemString(downKwargs, "window", window_obj) < 0) { Py_DECREF(downKwargs); return NULL; }

    PyObject* downResult = _mouseDown(self, mcrf::PyRef(PyTuple_New(0)).get(), downKwargs);
    Py_DECREF(downKwargs);
    if (!downResult) return NULL;
    Py_DECREF(downResult);

    // Move to target position
    if (duration > 0) {
        // Smooth movement
        int steps = static_cast<int>(duration * 60);  // 60 FPS
        for (int i = 1; i <= steps; i++) {
            int currentX = startX + (x - startX) * i / steps;
            int currentY = startY + (y - startY) * i / steps;
            injectMouseEvent(RawType::MouseMoved, currentX, currentY, mcrf::MouseButton::Left, 0.0f, false, window);
            sleep_ms(1000 / 60);  // 60 FPS
        }
    } else {
        injectMouseEvent(RawType::MouseMoved, x, y, mcrf::MouseButton::Left, 0.0f, false, window);
    }

    // Mouse up at target position
    PyObject* endPosObj = Py_BuildValue("(ii)", x, y);
    PyObject* upKwargs = PyDict_New();
    if (mcrf::dict_steal(upKwargs, "pos", endPosObj) < 0) { Py_XDECREF(upKwargs); return NULL; }
    if (mcrf::dict_steal(upKwargs, "button", PyUnicode_FromString(button)) < 0) { Py_DECREF(upKwargs); return NULL; }
    if (PyDict_SetItemString(upKwargs, "window", window_obj) < 0) { Py_DECREF(upKwargs); return NULL; }

    PyObject* upResult = _mouseUp(self, mcrf::PyRef(PyTuple_New(0)).get(), upKwargs);
    Py_DECREF(upKwargs);
    if (!upResult) return NULL;
    Py_DECREF(upResult);

    return exitOrNone();
}

// Drag relative - accepts dragRel(offset, duration, button)
PyObject* McRFPy_Automation::_dragRel(PyObject* self, PyObject* args, PyObject* kwargs) {
    if (McRFPy_API::propagatePendingExit()) return NULL;  // #557: nothing after an exit request
    static const char* kwlist[] = {"offset", "duration", "button", "window", NULL};
    PyObject* offset_obj;
    float duration = 0.0f;
    const char* button = "left";
    PyObject* window_obj = Py_None;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O|fs$O", const_cast<char**>(kwlist),
                                     &offset_obj, &duration, &button, &window_obj)) {
        return NULL;
    }
    mcrf::WindowId window;
    if (!windowArg(window_obj, window)) return NULL;

    int xOffset, yOffset;
    if (!PyPosition_FromObjectInt(offset_obj, &xOffset, &yOffset)) {
        return NULL;
    }

    // Get current position
    const mcrf::Vector2i current = pointerPosition(window);
    const int currentX = current.x, currentY = current.y;

    // Call dragTo with absolute position
    PyObject* targetPos = Py_BuildValue("(ii)", currentX + xOffset, currentY + yOffset);
    PyObject* dragKwargs = PyDict_New();
    if (mcrf::dict_steal(dragKwargs, "pos", targetPos) < 0) { Py_XDECREF(dragKwargs); return NULL; }
    if (mcrf::dict_steal(dragKwargs, "duration", PyFloat_FromDouble(duration)) < 0) { Py_DECREF(dragKwargs); return NULL; }
    if (mcrf::dict_steal(dragKwargs, "button", PyUnicode_FromString(button)) < 0) { Py_DECREF(dragKwargs); return NULL; }
    if (PyDict_SetItemString(dragKwargs, "window", window_obj) < 0) { Py_DECREF(dragKwargs); return NULL; }

    PyObject* result = _dragTo(self, mcrf::PyRef(PyTuple_New(0)).get(), dragKwargs);
    Py_DECREF(dragKwargs);

    return result;
}

// Method definitions for the automation module
static PyMethodDef automationMethods[] = {
    {"screenshot", (PyCFunction)McRFPy_Automation::_screenshot, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, screenshot,
         MCRF_SIG("(filename: str, *, window: Window | None = None)", "bool"),
         MCRF_DESC("Render the current state and save it to the specified file."),
         MCRF_ARGS_START
         MCRF_ARG("filename", "Path to the output image file (PNG, JPG, etc.)")
         MCRF_ARG("window", "The window (a mcrfpy.Window) to read or capture; None: the main window")
         MCRF_RETURNS("True if the file was saved successfully, False otherwise")
         MCRF_RAISES("RuntimeError", "If the game engine or render target is not initialized")
         MCRF_NOTE("Draw, then capture: every call renders the scene as it is at that moment into an offscreen target and saves that, synchronously, wherever it is called -- inside a Timer or other callback or outside one, headless or windowed alike. A capture inside a callback includes that callback's changes so far; two calls with a change in between give two different images. It advances no simulation time and does not touch the window; the profiler overlay and the developer tools (the engine overlay) are not in it. Each call costs one render. Raises RuntimeError if called while a frame is being rendered (e.g. from a warnings hook): there is no complete frame yet.")
     )},

    {"position", (PyCFunction)McRFPy_Automation::_position, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, position,
         MCRF_SIG("(*, window: Window | None = None)", "Vector"),
         MCRF_DESC("Get the mouse position: where the last mouse event, injected by automation or real, put the pointer."),
         MCRF_ARGS_START
         MCRF_ARG("window", "The window (a mcrfpy.Window) to read or capture; None: the main window")
         MCRF_RETURNS("Vector: the position in game coordinates ((0, 0) before any mouse event)")
     )},
    {"size", (PyCFunction)McRFPy_Automation::_size, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, size,
         MCRF_SIG("(*, window: Window | None = None)", "Vector"),
         MCRF_DESC("Get the current screen (render target) size as a Vector."),
         MCRF_ARGS_START
         MCRF_ARG("window", "The window (a mcrfpy.Window) to read or capture; None: the main window")
         MCRF_RETURNS("Vector: screen width and height in pixels")
     )},
    {"onScreen", (PyCFunction)McRFPy_Automation::_onScreen, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, onScreen,
         MCRF_SIG("(x: int, y: int, *, window: Window | None = None) or (pos: tuple | list | Vector, *, window: Window | None = None)", "bool"),
         MCRF_DESC("Check if a position is within the screen bounds."),
         MCRF_ARGS_START
         MCRF_ARG("x", "X coordinate (int), when passing two separate int arguments")
         MCRF_ARG("y", "Y coordinate (int), when passing two separate int arguments")
         MCRF_ARG("pos", "Position as (x, y) tuple, [x, y] list, or Vector")
         MCRF_ARG("window", "The window (a mcrfpy.Window) to read or capture; None: the main window")
         MCRF_RETURNS("True if the position is on screen, False otherwise")
     )},

    {"moveTo", (PyCFunction)McRFPy_Automation::_moveTo, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, moveTo,
         MCRF_SIG("(pos: tuple | list | Vector, duration: float = 0.0, *, window: Window | None = None)", "None"),
         MCRF_DESC("Move the mouse cursor to the specified position."),
         MCRF_ARGS_START
         MCRF_ARG("pos", "Target position as (x, y) tuple, [x, y] list, or Vector")
         MCRF_ARG("duration", "Time in seconds to take for the movement (default 0.0)")
         MCRF_ARG("window", "The window (a mcrfpy.Window) to send it to; None: the main window")
     )},
    {"moveRel", (PyCFunction)McRFPy_Automation::_moveRel, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, moveRel,
         MCRF_SIG("(offset: tuple | list | Vector, duration: float = 0.0, *, window: Window | None = None)", "None"),
         MCRF_DESC("Move the mouse cursor relative to its current position."),
         MCRF_ARGS_START
         MCRF_ARG("offset", "Offset as (x, y) tuple, [x, y] list, or Vector")
         MCRF_ARG("duration", "Time in seconds to take for the movement (default 0.0)")
         MCRF_ARG("window", "The window (a mcrfpy.Window) to send it to; None: the main window")
     )},
    {"dragTo", (PyCFunction)McRFPy_Automation::_dragTo, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, dragTo,
         MCRF_SIG("(pos: tuple | list | Vector, duration: float = 0.0, button: str = 'left', *, window: Window | None = None)", "None"),
         MCRF_DESC("Drag the mouse from the current position to the specified position."),
         MCRF_ARGS_START
         MCRF_ARG("pos", "Target position as (x, y) tuple, [x, y] list, or Vector")
         MCRF_ARG("duration", "Time in seconds for the drag (default 0.0)")
         MCRF_ARG("button", "Mouse button to use: 'left', 'right', 'middle', 'x1' or 'x2' (default 'left')")
         MCRF_ARG("window", "The window (a mcrfpy.Window) to send it to; None: the main window")
     )},
    {"dragRel", (PyCFunction)McRFPy_Automation::_dragRel, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, dragRel,
         MCRF_SIG("(offset: tuple | list | Vector, duration: float = 0.0, button: str = 'left', *, window: Window | None = None)", "None"),
         MCRF_DESC("Drag the mouse relative to its current position."),
         MCRF_ARGS_START
         MCRF_ARG("offset", "Offset as (x, y) tuple, [x, y] list, or Vector")
         MCRF_ARG("duration", "Time in seconds for the drag (default 0.0)")
         MCRF_ARG("button", "Mouse button to use: 'left', 'right', 'middle', 'x1' or 'x2' (default 'left')")
         MCRF_ARG("window", "The window (a mcrfpy.Window) to send it to; None: the main window")
     )},

    {"click", (PyCFunction)McRFPy_Automation::_click, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, click,
         MCRF_SIG("(pos: tuple | list | Vector | None = None, clicks: int = 1, interval: float = 0.0, button: str = 'left', *, window: Window | None = None)", "None"),
         MCRF_DESC("Click the mouse at the specified position."),
         MCRF_ARGS_START
         MCRF_ARG("pos", "Position as (x, y) tuple, [x, y] list, Vector, or None for current position")
         MCRF_ARG("clicks", "Number of clicks to perform (default 1)")
         MCRF_ARG("interval", "Seconds between clicks when clicks > 1 (default 0.0)")
         MCRF_ARG("button", "Mouse button: 'left', 'right', 'middle', 'x1' or 'x2' (default 'left')")
         MCRF_ARG("window", "The window (a mcrfpy.Window) to send it to; None: the main window")
     )},
    {"rightClick", (PyCFunction)McRFPy_Automation::_rightClick, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, rightClick,
         MCRF_SIG("(pos: tuple | list | Vector | None = None, *, window: Window | None = None)", "None"),
         MCRF_DESC("Right-click the mouse at the specified position."),
         MCRF_ARGS_START
         MCRF_ARG("pos", "Position as (x, y) tuple, [x, y] list, Vector, or None for current position")
         MCRF_ARG("window", "The window (a mcrfpy.Window) to send it to; None: the main window")
     )},
    {"middleClick", (PyCFunction)McRFPy_Automation::_middleClick, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, middleClick,
         MCRF_SIG("(pos: tuple | list | Vector | None = None, *, window: Window | None = None)", "None"),
         MCRF_DESC("Middle-click the mouse at the specified position."),
         MCRF_ARGS_START
         MCRF_ARG("pos", "Position as (x, y) tuple, [x, y] list, Vector, or None for current position")
         MCRF_ARG("window", "The window (a mcrfpy.Window) to send it to; None: the main window")
     )},
    {"doubleClick", (PyCFunction)McRFPy_Automation::_doubleClick, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, doubleClick,
         MCRF_SIG("(pos: tuple | list | Vector | None = None, *, window: Window | None = None)", "None"),
         MCRF_DESC("Double-click the mouse at the specified position."),
         MCRF_ARGS_START
         MCRF_ARG("pos", "Position as (x, y) tuple, [x, y] list, Vector, or None for current position")
         MCRF_ARG("window", "The window (a mcrfpy.Window) to send it to; None: the main window")
     )},
    {"tripleClick", (PyCFunction)McRFPy_Automation::_tripleClick, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, tripleClick,
         MCRF_SIG("(pos: tuple | list | Vector | None = None, *, window: Window | None = None)", "None"),
         MCRF_DESC("Triple-click the mouse at the specified position."),
         MCRF_ARGS_START
         MCRF_ARG("pos", "Position as (x, y) tuple, [x, y] list, Vector, or None for current position")
         MCRF_ARG("window", "The window (a mcrfpy.Window) to send it to; None: the main window")
     )},
    {"scroll", (PyCFunction)McRFPy_Automation::_scroll, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, scroll,
         MCRF_SIG("(clicks: int, pos: tuple | list | Vector | None = None, horizontal: bool = False, *, window: Window | None = None)", "None"),
         MCRF_DESC("Turn the mouse wheel at the specified position: one wheel event, which on_scroll(pos, delta) receives with delta = (0, clicks), or (clicks, 0) with horizontal=True."),
         MCRF_ARGS_START
         MCRF_ARG("clicks", "Notches to turn: vertically positive = up, negative = down; horizontally positive = right, negative = left")
         MCRF_ARG("pos", "Position as (x, y) tuple, [x, y] list, Vector, or None for current position")
         MCRF_ARG("horizontal", "Turn the horizontal wheel instead (delta.x = clicks)")
         MCRF_ARG("window", "The window (a mcrfpy.Window) to send it to; None: the main window")
         MCRF_NOTE("Like click(pos), a pos moves the simulated mouse there first (firing hover "
                   "enter/exit), then scrolls; the drawable under pos that handles on_scroll receives it, "
                   "then its ancestors until one returns a truthy value.")
         MCRF_LINK("docs/input.md", "Input guide: the event model")
     )},
    {"mouseDown", (PyCFunction)McRFPy_Automation::_mouseDown, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, mouseDown,
         MCRF_SIG("(pos: tuple | list | Vector | None = None, button: str = 'left', *, window: Window | None = None)", "None"),
         MCRF_DESC("Press and hold a mouse button at the specified position."),
         MCRF_ARGS_START
         MCRF_ARG("pos", "Position as (x, y) tuple, [x, y] list, Vector, or None for current position")
         MCRF_ARG("button", "Mouse button: 'left', 'right', 'middle', 'x1' or 'x2' (default 'left')")
         MCRF_ARG("window", "The window (a mcrfpy.Window) to send it to; None: the main window")
     )},
    {"mouseUp", (PyCFunction)McRFPy_Automation::_mouseUp, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, mouseUp,
         MCRF_SIG("(pos: tuple | list | Vector | None = None, button: str = 'left', *, window: Window | None = None)", "None"),
         MCRF_DESC("Release a mouse button at the specified position."),
         MCRF_ARGS_START
         MCRF_ARG("pos", "Position as (x, y) tuple, [x, y] list, Vector, or None for current position")
         MCRF_ARG("button", "Mouse button: 'left', 'right', 'middle', 'x1' or 'x2' (default 'left')")
         MCRF_ARG("window", "The window (a mcrfpy.Window) to send it to; None: the main window")
     )},
    {"mouseLeave", (PyCFunction)McRFPy_Automation::_mouseLeave, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, mouseLeave,
         MCRF_SIG("(*, window: Window | None = None)", "None"),
         MCRF_DESC("Simulate the cursor leaving the window, clearing all hover state. "
                   "Every hovered drawable fires its on_exit, every hovered grid fires "
                   "on_cell_exit, and Grid.hovered_cell becomes None."),
         MCRF_ARGS_START
         MCRF_ARG("window", "The window (a mcrfpy.Window) to send it to; None: the main window")
         MCRF_NOTE("Takes no position: the cursor is outside the window, so there is none. "
                   "Exit callbacks receive the last position passed to moveTo/click.")
     )},
    {"loseFocus", (PyCFunction)McRFPy_Automation::_loseFocus, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, loseFocus,
         MCRF_SIG("(*, window: Window | None = None)", "None"),
         MCRF_DESC("Simulate the window losing focus (alt-tab), clearing all hover state. "
                   "Every hovered drawable fires its on_exit, every hovered grid fires "
                   "on_cell_exit, and Grid.hovered_cell becomes None."),
         MCRF_ARGS_START
         MCRF_ARG("window", "The window (a mcrfpy.Window) to send it to; None: the main window")
         MCRF_NOTE("An unfocused window is delivered no mouse motion, so the engine cannot "
                   "know where the pointer is; hovering nothing is the only truthful state. "
                   "Hover is restored by the next mouse movement after focus returns. "
                   "Also forgets held keys, sets window.focused False and, if the window was "
                   "focused, calls window.on_unfocus.")
     )},
    {"gainFocus", (PyCFunction)McRFPy_Automation::_gainFocus, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, gainFocus,
         MCRF_SIG("(*, window: Window | None = None)", "None"),
         MCRF_DESC("Simulate the window gaining focus: window.focused becomes True and, if the "
                   "window was not focused, window.on_focus is called."),
         MCRF_ARGS_START
         MCRF_ARG("window", "The window (a mcrfpy.Window) to send it to; None: the main window")
         MCRF_NOTE("Hover is not restored until the next mouse movement, as for a real window.")
     )},

    {"typewrite", (PyCFunction)McRFPy_Automation::_typewrite, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, typewrite,
         MCRF_SIG("(message: str, interval: float = 0.0, *, window: Window | None = None)", "None"),
         MCRF_DESC("Type text as key presses: each character is a press and release of the key "
                   "that types it on a US layout, delivered to on_key. Uppercase letters and "
                   "shifted symbols hold LEFT_SHIFT around the key; '\\n' is ENTER, '\\t' is TAB."),
         MCRF_ARGS_START
         MCRF_ARG("message", "Text to type: letters, digits, space, US-keyboard punctuation, '\\n', '\\t'")
         MCRF_ARG("interval", "Seconds to wait between characters (default 0.0)")
         MCRF_ARG("window", "The window (a mcrfpy.Window) to send it to; None: the main window")
         MCRF_RAISES("ValueError", "If a character has no key (e.g. 'é', '\\r'); checked before any key is sent")
         MCRF_NOTE("typewrite('a') is on_key(Key.A, PRESSED), on_text('a'), on_key(Key.A, RELEASED), "
                   "as a US keyboard delivers it. '\\n' and '\\t' are keys and send no text. "
                   "For characters no US key types, use typeText().")
     )},
    {"typeText", (PyCFunction)McRFPy_Automation::_typeText, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, typeText,
         MCRF_SIG("(text: str, *, window: Window | None = None)", "None"),
         MCRF_DESC("Type text with no key presses: deliver each code point of text to the scene's "
                   "on_text handler, as a keyboard layout, dead key or IME would."),
         MCRF_ARGS_START
         MCRF_ARG("text", "Characters to type, delivered one code point per on_text call")
         MCRF_ARG("window", "The window (a mcrfpy.Window) to send it to; None: the main window")
         MCRF_RAISES("ValueError", "If a character is a control character or not a Unicode scalar "
                     "(Enter, Tab, Backspace, Escape are keys); checked before anything is sent")
         MCRF_NOTE("on_key receives nothing. Use typewrite() to also exercise the US key presses.")
     )},
    {"hotkey", (PyCFunction)McRFPy_Automation::_hotkey, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, hotkey,
         MCRF_SIG("(*keys: str, window: Window | None = None)", "None"),
         MCRF_DESC("Press a hotkey combination by pressing all keys in order then releasing in reverse."),
         MCRF_ARGS_START
         MCRF_ARG("*keys", "Key names to press, e.g. 'ctrl', 'c'")
         MCRF_ARG("window", "The window (a mcrfpy.Window) to send it to; None: the main window")
         MCRF_RAISES("ValueError", "If any key name is not recognized")
     )},
    {"keyDown", (PyCFunction)McRFPy_Automation::_keyDown, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, keyDown,
         MCRF_SIG("(key: str, *, window: Window | None = None)", "None"),
         MCRF_DESC("Press and hold a keyboard key."),
         MCRF_ARGS_START
         MCRF_ARG("key", "Key name string, e.g. 'a', 'enter', 'ctrl', 'f1'")
         MCRF_ARG("window", "The window (a mcrfpy.Window) to send it to; None: the main window")
         MCRF_RAISES("ValueError", "If the key name is not recognized")
     )},
    {"keyUp", (PyCFunction)McRFPy_Automation::_keyUp, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(automation, keyUp,
         MCRF_SIG("(key: str, *, window: Window | None = None)", "None"),
         MCRF_DESC("Release a keyboard key."),
         MCRF_ARGS_START
         MCRF_ARG("key", "Key name string, e.g. 'a', 'enter', 'ctrl', 'f1'")
         MCRF_ARG("window", "The window (a mcrfpy.Window) to send it to; None: the main window")
         MCRF_RAISES("ValueError", "If the key name is not recognized")
     )},

    {NULL, NULL, 0, NULL}
};

// Module definition for mcrfpy.automation
static PyModuleDef automationModule = {
    PyModuleDef_HEAD_INIT,
    "mcrfpy.automation",
    "Automation API for McRogueFace - PyAutoGUI-compatible interface.\n\n"
    "Every mouse position, given or returned, is in game coordinates (the space the UI is laid "
    "out in, Window.game_resolution), headless and windowed alike, whatever the window size and "
    "scaling_mode: a handler receives exactly the position the event was sent to. Events are "
    "delivered to the engine directly; the hardware cursor does not move.",
    -1,
    automationMethods
};

// Initialize automation submodule
PyObject* McRFPy_Automation::init_automation_module() {
    PyObject* module = PyModule_Create(&automationModule);
    if (module == NULL) {
        return NULL;
    }

    return module;
}
