#include "PyMouse.h"
#include "InputDocs.h"
#include "McRFPy_API.h"
#include "McRFPy_Automation.h"
#include "GameEngine.h"
#include "Capabilities.h"   // #732 S1: desktop_pointer
#include "McRFPy_Doc.h"
#include "PyVector.h"
#include "PyWrap.h"      // #590: mcrf::to_python
#include "platform/Platform.h"  // #755: real-time button state, the platform window
#include "Display.h"            // require_display_py
#include <stdexcept>

PyObject* PyMouse::create()
{
    auto* self = (PyMouseObject*)mcrfpydef::PyMouseType.tp_alloc(&mcrfpydef::PyMouseType, 0);
    if (!self) return NULL;
    // Tracked state starts at the window system's defaults
    self->cursor_visible = true;
    self->cursor_grabbed = false;
    return (PyObject*)self;
}

// #601: the engine's pointer, in game coordinates, in every mode (it was window pixels of
// the hardware cursor when windowed, and the automation cursor headless).
static mcrf::Vector2i getMousePosition()
{
    return McRFPy_Automation::pointerPosition();
}

// The button's real-time state from the window system: 1 pressed, 0 not, -1 with a
// RuntimeError set when there is no window system to ask (SDL3 cannot start its video
// subsystem, #731).
static int buttonPressed(mcrf::MouseButton button, const char* what)
{
    if (!mcrf::require_display_py(what)) return -1;
    try {
        return mcrf::platform::isButtonPressed(button) ? 1 : 0;
    } catch (const std::exception& e) {
        PyErr_Format(PyExc_RuntimeError, "%s: %s", what, e.what());
        return -1;
    }
}

PyObject* PyMouse::repr(PyObject* obj)
{
    mcrf::Vector2i pos = getMousePosition();
    const int left = buttonPressed(mcrf::MouseButton::Left, "repr(mcrfpy.mouse)");
    if (left < 0) return NULL;
    const int right = buttonPressed(mcrf::MouseButton::Right, "repr(mcrfpy.mouse)");
    if (right < 0) return NULL;
    const int middle = buttonPressed(mcrf::MouseButton::Middle, "repr(mcrfpy.mouse)");
    if (middle < 0) return NULL;

    PyMouseObject* self = (PyMouseObject*)obj;

    std::ostringstream ss;
    ss << "<Mouse pos=(" << pos.x << ", " << pos.y << ")"
       << " left=" << (left ? "True" : "False")
       << " right=" << (right ? "True" : "False")
       << " middle=" << (middle ? "True" : "False")
       << " visible=" << (self->cursor_visible ? "True" : "False")
       << " grabbed=" << (self->cursor_grabbed ? "True" : "False") << ">";

    std::string repr_str = ss.str();
    return PyUnicode_DecodeUTF8(repr_str.c_str(), repr_str.size(), "replace");
}

PyObject* PyMouse::get_x(PyObject* self, void* closure)
{
    mcrf::Vector2i pos = getMousePosition();
    return PyLong_FromLong(pos.x);
}

PyObject* PyMouse::get_y(PyObject* self, void* closure)
{
    mcrf::Vector2i pos = getMousePosition();
    return PyLong_FromLong(pos.y);
}

// #732 S1: the pointer in desktop coordinates, which do not move with a window (dragging a
// borderless window needs it). None headless.
PyObject* PyMouse::get_desktop_pos(PyObject* self, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game || game->isHeadless()) Py_RETURN_NONE;
    mcrf::Vector2i p;
    // #732 S1: SDL's pointer state is the device thread's (a mcrfpy.lock() holder is answered there).
    const bool ok = game->runOnDeviceThread("mcrfpy.mouse.desktop_pos", [&] {
        try {
            // An explicit request the platform cannot meet raises (native Wayland).
            const std::string why = mcrf::capabilities::why("desktop_pointer");
            if (!why.empty()) {
                PyErr_SetString(PyExc_RuntimeError, why.c_str());
                return false;
            }
            p = mcrf::platform::desktopPointer();
            return true;
        } catch (const std::exception& e) {
            PyErr_SetString(PyExc_RuntimeError, e.what());
            return false;
        }
    });
    if (!ok) return NULL;
    return PyObject_CallFunction((PyObject*)&mcrfpydef::PyVectorType, "ff", float(p.x), float(p.y));
}

PyObject* PyMouse::get_pos(PyObject* self, void* closure)
{
    mcrf::Vector2i pos = getMousePosition();

    // Return a Vector object
    return PyObject_CallFunction((PyObject*)&mcrfpydef::PyVectorType, "ff", (float)pos.x, (float)pos.y);
}

PyObject* PyMouse::get_left(PyObject* self, void* closure)
{
    const int pressed = buttonPressed(mcrf::MouseButton::Left, "mcrfpy.mouse.left");
    if (pressed < 0) return NULL;
    return PyBool_FromLong(pressed);
}

PyObject* PyMouse::get_right(PyObject* self, void* closure)
{
    const int pressed = buttonPressed(mcrf::MouseButton::Right, "mcrfpy.mouse.right");
    if (pressed < 0) return NULL;
    return PyBool_FromLong(pressed);
}

PyObject* PyMouse::get_middle(PyObject* self, void* closure)
{
    const int pressed = buttonPressed(mcrf::MouseButton::Middle, "mcrfpy.mouse.middle");
    if (pressed < 0) return NULL;
    return PyBool_FromLong(pressed);
}

PyObject* PyMouse::get_visible(PyObject* self, void* closure)
{
    PyMouseObject* mouse = (PyMouseObject*)self;
    return PyBool_FromLong(mouse->cursor_visible);
}

int PyMouse::set_visible(PyObject* self, PyObject* value, void* closure)
{
    if (!PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "visible must be a boolean");
        return -1;
    }

    PyMouseObject* mouse = (PyMouseObject*)self;
    const int visible_truth = PyObject_IsTrue(value);
    if (visible_truth < 0) return -1;
    bool visible = visible_truth != 0;
    mouse->cursor_visible = visible;

    // Apply to window if available
    GameEngine* engine = McRFPy_API::game;
    if (engine && !engine->isHeadless()) {
        if (auto* window = engine->platformWindow()) {
            window->setCursorVisible(visible);
        }
    }

    return 0;
}

PyObject* PyMouse::get_grabbed(PyObject* self, void* closure)
{
    PyMouseObject* mouse = (PyMouseObject*)self;
    return PyBool_FromLong(mouse->cursor_grabbed);
}

int PyMouse::set_grabbed(PyObject* self, PyObject* value, void* closure)
{
    if (!PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "grabbed must be a boolean");
        return -1;
    }

    PyMouseObject* mouse = (PyMouseObject*)self;
    const int grabbed_truth = PyObject_IsTrue(value);
    if (grabbed_truth < 0) return -1;
    bool grabbed = grabbed_truth != 0;
    mouse->cursor_grabbed = grabbed;

    // Apply to window if available
    GameEngine* engine = McRFPy_API::game;
    if (engine && !engine->isHeadless()) {
        if (auto* window = engine->platformWindow()) {
            window->setCursorGrabbed(grabbed);
        }
    }

    return 0;
}

// #590: the drawable holding the mouse capture (WindowInput::capture of window 0), or None.
PyObject* PyMouse::get_capture(PyObject* self, void* closure)
{
    GameEngine* engine = McRFPy_API::game;
    if (!engine) Py_RETURN_NONE;
    return mcrf::to_python(engine->userMouseCaptureHolder());   // #730: never an overlay drawable
}

PyGetSetDef PyMouse::getsetters[] = {
    // Position (read-only)
    {"x", (getter)PyMouse::get_x, NULL,
     MCRF_PROPERTY(x, "Mouse X position in game coordinates, as of the last mouse event, real or injected by automation (read-only)."), NULL},
    {"y", (getter)PyMouse::get_y, NULL,
     MCRF_PROPERTY(y, "Mouse Y position in game coordinates, as of the last mouse event, real or injected by automation (read-only)."), NULL},
    {"pos", (getter)PyMouse::get_pos, NULL,
     MCRF_PROPERTY(pos, "Mouse position as a Vector in game coordinates, as of the last mouse event, real or injected by automation (read-only)."), NULL},
    {"desktop_pos", (getter)PyMouse::get_desktop_pos, NULL,
     MCRF_PROPERTY(desktop_pos, "The pointer in desktop coordinates (Vector | None, read-only), asked of the "
         "window system now. It does not move with a window, so it is what dragging a borderless window "
         "needs (Window.pos is in the same coordinates). None headless. Raises RuntimeError where "
         "mcrfpy.capabilities.desktop_pointer is False (native Wayland reports the pointer only over "
         "the focused window); the message is its why()."), NULL},

    // Button state (read-only)
    {"left", (getter)PyMouse::get_left, NULL,
     MCRF_PROPERTY(left, "True if left mouse button is currently pressed (read-only)."), NULL},
    {"right", (getter)PyMouse::get_right, NULL,
     MCRF_PROPERTY(right, "True if right mouse button is currently pressed (read-only)."), NULL},
    {"middle", (getter)PyMouse::get_middle, NULL,
     MCRF_PROPERTY(middle, "True if middle mouse button is currently pressed (read-only)."), NULL},

    // Cursor control (read-write)
    {"visible", (getter)PyMouse::get_visible, (setter)PyMouse::set_visible,
     MCRF_PROPERTY(visible, "Whether the mouse cursor is visible (default: True)."), NULL},
    {"grabbed", (getter)PyMouse::get_grabbed, (setter)PyMouse::set_grabbed,
     MCRF_PROPERTY(grabbed, "Whether the mouse cursor is confined to the window (default: False)."), NULL},

    // #590: mouse capture
    {"capture", (getter)PyMouse::get_capture, NULL,
     MCRF_PROPERTY(capture, "The drawable holding the mouse capture, or None (Drawable | None, read-only). "
         "A press that a drawable's handler consumes (on_click or, for a Grid, on_cell_click returning something truthy) "
         "captures the mouse for it; a press nobody consumes captures nothing. Until every button it took is released, "
         "it alone receives every button press and release through on_click (they do not bubble to its ancestors) and every motion through on_move, wherever the pointer is "
         "(other drawables still get their hover callbacks; the wheel is not captured). "
         "A release made over it reaches its on_cell_click too, as any click does; one made elsewhere reaches on_click only. "
         "A release the window never receives is delivered to it, at the last known position, on the next press of that button "
         "or when the window loses focus. Making another scene current releases it (its holder gets the release). "
         "Not the same as grabbed, which confines the cursor to the window." MCRF_INPUT_GUIDE), NULL},

    {NULL}
};
