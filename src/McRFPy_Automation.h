#pragma once
#include "Common.h"
#include "platform/Platform.h"  // #755: RawEvent
#include "InputEvent.h"         // #732 S5a: WindowId
#include "Python.h"
#include <string>
#include <chrono>
#include <thread>

class GameEngine;

class McRFPy_Automation {
public:
    // Initialize the automation submodule
    static PyObject* init_automation_module();
    
    // Screenshot functionality
    static PyObject* _screenshot(PyObject* self, PyObject* args, PyObject* kwargs);
    
    // Mouse position and screen info
    static PyObject* _position(PyObject* self, PyObject* args, PyObject* kwargs);
    static PyObject* _size(PyObject* self, PyObject* args, PyObject* kwargs);
    static PyObject* _onScreen(PyObject* self, PyObject* args, PyObject* kwargs);
    
    // Mouse movement
    static PyObject* _moveTo(PyObject* self, PyObject* args, PyObject* kwargs);
    static PyObject* _moveRel(PyObject* self, PyObject* args, PyObject* kwargs);
    static PyObject* _dragTo(PyObject* self, PyObject* args, PyObject* kwargs);
    static PyObject* _dragRel(PyObject* self, PyObject* args, PyObject* kwargs);
    
    // Mouse clicks
    static PyObject* _click(PyObject* self, PyObject* args, PyObject* kwargs);
    static PyObject* _rightClick(PyObject* self, PyObject* args, PyObject* kwargs);
    static PyObject* _middleClick(PyObject* self, PyObject* args, PyObject* kwargs);
    static PyObject* _doubleClick(PyObject* self, PyObject* args, PyObject* kwargs);
    static PyObject* _tripleClick(PyObject* self, PyObject* args, PyObject* kwargs);
    static PyObject* _scroll(PyObject* self, PyObject* args, PyObject* kwargs);
    static PyObject* _mouseDown(PyObject* self, PyObject* args, PyObject* kwargs);
    static PyObject* _mouseUp(PyObject* self, PyObject* args, PyObject* kwargs);
    static PyObject* _mouseLeave(PyObject* self, PyObject* args, PyObject* kwargs);  // #363
    static PyObject* _loseFocus(PyObject* self, PyObject* args, PyObject* kwargs);   // #367
    static PyObject* _gainFocus(PyObject* self, PyObject* args, PyObject* kwargs);   // #591
    
    // Keyboard
    static PyObject* _typewrite(PyObject* self, PyObject* args, PyObject* kwargs);
    static PyObject* _hotkey(PyObject* self, PyObject* args, PyObject* kwargs);
    static PyObject* _typeText(PyObject* self, PyObject* args, PyObject* kwargs);  // #495
    static PyObject* _keyDown(PyObject* self, PyObject* args, PyObject* kwargs);
    static PyObject* _keyUp(PyObject* self, PyObject* args, PyObject* kwargs);
    
    // Helper functions. #732 S5a: `window` is the engine window the event is routed to (the
    // window= argument; 0 is the main window).
    static void injectMouseEvent(mcrf::platform::RawEvent::Type type, int x, int y, mcrf::MouseButton button = mcrf::MouseButton::Left, float scrollDelta = 0.0f, bool horizontal = false, mcrf::WindowId window = 0);
    // #367 - Window-level events (LostFocus, GainedFocus) carry no payload at all, so
    // they do not belong in injectMouseEvent's coordinate-bearing signature.
    static void injectWindowEvent(mcrf::platform::RawEvent::Type type, mcrf::WindowId window = 0);
    static void injectKeyEvent(mcrf::platform::RawEvent::Type type, mcrf::Key key, mcrf::WindowId window = 0);
    static void injectTextEvent(uint32_t codepoint, mcrf::WindowId window = 0);  // #495
    // #732 S5a: the window= argument: None (or nullptr) is the main window (0), a mcrfpy.Window
    // is its id. False with TypeError (anything else) or RuntimeError (a window that no longer
    // exists) set.
    static bool windowArg(PyObject* obj, mcrf::WindowId& out);
    static bool isTypeable(Py_UCS4 ch);  // #495: printable, i.e. text rather than a key
    // #433 - The key typing a character (US layout); false if no key types it.
    static bool charToKeyStroke(Py_UCS4 ch, mcrf::Key* key, bool* shift);
    static mcrf::Key stringToKey(const std::string& keyName);
    static void sleep_ms(int milliseconds);
    
    // #601 - The engine's pointer position in `window` (the main window by default), game
    // coordinates (rounded); (0, 0) without an engine.
    static mcrf::Vector2i pointerPosition(mcrf::WindowId window = 0);

private:
    static GameEngine* getGameEngine();
};