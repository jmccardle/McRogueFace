// PyCapabilities.cpp -- PyCapabilities.h (#732 S1).

#include "PyCapabilities.h"
#include "Capabilities.h"
#include "GameEngine.h"
#include "McRFPy_API.h"
#include "McRFPy_Doc.h"

#include <stdexcept>
#include <string>

namespace {

// Every answer that asks SDL, Xlib (SDL's Display, the process-wide X error handler), the render
// device or a live window is computed on the device thread: at once there, by the main thread
// for a mcrfpy.lock() holder, and RuntimeError on any other thread (GameEngine::runOnDeviceThread,
// as Shader() does). A snapshot would not be live (a compositor that starts shows at once).
template <typename F>
PyObject* answer(const char* what, F&& f)
{
    PyObject* out = nullptr;
    auto work = [&]() -> bool {
        try {
            out = f();
        } catch (const std::exception& e) {
            PyErr_SetString(PyExc_RuntimeError, e.what());
            out = nullptr;
        }
        return out != nullptr;
    };
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
        return nullptr;
    }
    if (!game->runOnDeviceThread(what, work)) {
        Py_XDECREF(out);
        return nullptr;
    }
    return out;
}

// A boolean capability; the closure is its name (Capabilities.h).
PyObject* get_capability(PyObject*, void* closure)
{
    const char* name = static_cast<const char*>(closure);
    return answer("mcrfpy.capabilities", [&] {
        return PyBool_FromLong(mcrf::capabilities::why(name).empty());
    });
}

PyObject* str_or_none(const std::string& s)
{
    if (s.empty()) Py_RETURN_NONE;
    return PyUnicode_FromStringAndSize(s.data(), Py_ssize_t(s.size()));
}

PyObject* get_platform(PyObject*, void*) { return str_or_none(mcrf::capabilities::platform()); }
PyObject* get_backend(PyObject*, void*) { return str_or_none(mcrf::capabilities::backend()); }
PyObject* get_video_driver(PyObject*, void*)
{
    return answer("mcrfpy.capabilities", [] { return str_or_none(mcrf::capabilities::videoDriver()); });
}
PyObject* get_renderer(PyObject*, void*)
{
    return answer("mcrfpy.capabilities", [] { return str_or_none(mcrf::capabilities::renderer()); });
}

PyObject* why(PyObject*, PyObject* arg)
{
    const char* name = PyUnicode_Check(arg) ? PyUnicode_AsUTF8(arg) : nullptr;
    if (!name) {
        if (!PyErr_Occurred())
            PyErr_Format(PyExc_TypeError, "why() takes a capability name (str), not %.200s",
                         Py_TYPE(arg)->tp_name);
        return nullptr;
    }
    if (!mcrf::capabilities::known(name)) {
        PyErr_Format(PyExc_AttributeError, "'mcrfpy.Capabilities' has no capability '%s'", name);
        return nullptr;
    }
    const std::string n(name);
    return answer("mcrfpy.capabilities.why()", [&] {
        const std::string text = mcrf::capabilities::why(n);
        return PyUnicode_FromStringAndSize(text.data(), Py_ssize_t(text.size()));
    });
}

PyObject* report(PyObject*, PyObject*)
{
    return answer("mcrfpy.capabilities.report()", [] {
        const std::string text = mcrf::capabilities::report();
        return PyUnicode_FromStringAndSize(text.data(), Py_ssize_t(text.size()));
    });
}

#define MCRF_CAP(name, text) \
    {name, (getter)get_capability, NULL, MCRF_PROPERTY(name, "(bool, read-only) " text), (void*)name}

} // namespace

PyObject* PyCapabilities::create()
{
    return PyType_GenericAlloc(&mcrfpydef::PyCapabilitiesType, 0);
}

PyObject* PyCapabilities::repr(PyObject*)
{
    return PyUnicode_FromString("<Capabilities: mcrfpy.capabilities.report() lists them>");
}

// Every name in Capabilities.cpp's table has one entry here (window_style_headless_test.py
// holds the two together).
PyGetSetDef PyCapabilities::getsetters[] = {
    {"platform", (getter)get_platform, NULL,
     MCRF_PROPERTY(platform, "(str, read-only) The platform this build runs on: 'linux', 'windows', 'macos' or 'web'."), NULL},
    {"backend", (getter)get_backend, NULL,
     MCRF_PROPERTY(backend, "(str, read-only) The backend this build has: 'sdl3' or 'null'."), NULL},
    {"video_driver", (getter)get_video_driver, NULL,
     MCRF_PROPERTY(video_driver, "(str | None, read-only) The window system in use: 'x11', 'wayland', 'windows', 'cocoa' or 'emscripten'; None when none has started (headless with no display, the null backend)."), NULL},
    {"renderer", (getter)get_renderer, NULL,
     MCRF_PROPERTY(renderer, "(str | None, read-only) What draws: 'OpenGL 3.3 core (...)' or 'OpenGL ES 3.0 (...)' with the driver's version and renderer; None with no rasterizer."), NULL},
    MCRF_CAP("window_transparent", "A window can be transparent (Window.transparent). X11 needs the ARGB visual and a compositing manager."),
    MCRF_CAP("window_borderless", "A window can have no border or title bar (Window.borderless)."),
    MCRF_CAP("window_always_on_top", "A window can stay above others (Window.always_on_top). X11 needs a window manager that supports _NET_WM_STATE_ABOVE; native Wayland has no such protocol."),
    MCRF_CAP("window_skip_taskbar", "A window can have no taskbar entry (Window.skip_taskbar). X11 needs a window manager that supports _NET_WM_STATE_SKIP_TASKBAR."),
    MCRF_CAP("window_unfocusable", "A window can refuse the keyboard focus (Window.focusable = False)."),
    MCRF_CAP("window_position", "A window can be placed on the desktop (Window.pos, Window.center())."),
    MCRF_CAP("desktop_pointer", "The pointer can be read in desktop coordinates (mouse.desktop_pos), wherever it is. Native Wayland reports it only over the focused window."),
    MCRF_CAP("window_click_through", "Clicks on a window's empty pixels can reach the desktop. Not built yet (#784)."),
    MCRF_CAP("multiple_windows", "More than one window. Not built yet (#732)."),
    MCRF_CAP("tray", "A system tray icon (mcrfpy.Tray). False headless, on the null backend and the web, and on Linux without the GTK 3 and AppIndicator libraries. Linux (AppIndicator) shows no tooltip."),
    MCRF_CAP("global_hotkey", "A key chord heard while another program has the focus. Not built yet (#732)."),
    MCRF_CAP("global_hotkey_release", "A global hotkey's release as well as its press. Not built yet (#732)."),
    MCRF_CAP("rasterizer", "Drawing: screenshots, render targets, scene transitions. False on the null backend and with no display."),
    MCRF_CAP("shaders", "User shaders (mcrfpy.Shader)."),
    MCRF_CAP("render_targets", "Offscreen drawing (Frame.cache_subtree, Sprite(snapshot=), transitions)."),
    MCRF_CAP("audio_device", "Sound is heard: audio is on and a playback device is there. Without it Sound and Music play silently."),
    MCRF_CAP("threads", "Python threads run beside the engine (mcrfpy.lock()). False on the web."),
    MCRF_CAP("processes", "Programs can be started (subprocess, a TerminalLayer's PTY). False on the web."),
    {NULL}
};

PyMethodDef PyCapabilities::methods[] = {
    {"why", (PyCFunction)why, METH_O,
     MCRF_METHOD(Capabilities, why,
         MCRF_SIG("(name: str)", "str"),
         MCRF_DESC("Why a capability is False: one sentence that names it, or '' when it is True."),
         MCRF_ARGS_START
         MCRF_ARG("name", "A boolean capability's attribute name, such as 'window_always_on_top'.")
         MCRF_RETURNS("str: '' when available, else the reason; the same text as the RuntimeError an explicit request for it raises.")
         MCRF_RAISES("AttributeError", "name is not a capability")
     )},
    {"report", (PyCFunction)report, METH_NOARGS,
     MCRF_METHOD(Capabilities, report,
         MCRF_SIG("()", "str"),
         MCRF_DESC("Every value and capability, one per line, each False one with its reason."),
         MCRF_RETURNS("str: the text `mcrogueface --capabilities` prints.")
     )},
    {NULL}
};
