#include "PyWindow.h"
#include "PySceneTransition.h"
#include "PyKey.h"
#include "Display.h"
#include "PyWrap.h"
#include "GameEngine.h"
#include "McRFPy_API.h"
#include "McRFPy_Doc.h"
#include "Common.h"
#include "platform/Platform.h"  // #755: the window is the platform backend's
#include "PySceneObject.h"      // #731 B6: Window.scene
#include "PyVector.h"
#include "Capabilities.h"       // #732 S1
#include <cmath>
#include <cstring>

// The platform window of a windowed engine (callers have checked isHeadless()).
static mcrf::platform::Window& platformWindow(GameEngine* game)
{
    return *game->platformWindow();
}

// Runs a platform call that may fail (the backend could not apply new window settings) and
// turns its exception into a RuntimeError. false when it raised.
template <typename F>
static bool windowCall(F&& f)
{
    try {
        f();
        return true;
    } catch (const std::exception& e) {
        PyErr_Format(PyExc_RuntimeError, "Window: %s", e.what());
        return false;
    }
}

// #732 S1: `f` (a call on the platform window) on the device thread, where windows live: at once
// there, run by the main thread for a mcrfpy.lock() holder, RuntimeError on any other thread
// (GameEngine::runOnDeviceThread). `f` returns false with a Python error set, or throws.
template <typename F>
static bool onDeviceThread(const std::string& what, F&& f)
{
    return McRFPy_API::game->runOnDeviceThread(what.c_str(), [&]() -> bool {
        bool ok = false;
        if (!windowCall([&] { ok = f(); })) return false;
        return ok;
    });
}

// #731 B6: the engine window `self` is, or nullptr with a RuntimeError set.
static mcrf::EngineWindow* windowOf(PyWindowObject* self)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
        return nullptr;
    }
    try {
        return &game->window(self->id);
    } catch (const std::logic_error&) {
        PyErr_Format(PyExc_RuntimeError, "Window %u no longer exists", (unsigned)self->id);
        return nullptr;
    }
}

PyObject* PyWindow::pyobject_for(mcrf::EngineWindow& window)
{
    const mcrf::WindowId id = window.id;
    PyObject* w = mcrf::cached_wrapper<PyWindowObject>(window.serial, &mcrfpydef::PyWindowType,
        [id](PyWindowObject* obj) { obj->id = id; obj->weakreflist = nullptr; });
    if (w) window.syncIdentityPin(true);
    return w;
}

PyObject* PyWindow::instance()
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
        return NULL;
    }
    // main window: mcrfpy.window
    return pyobject_for(game->mainWindow());
}

PyObject* PyWindow::get(PyObject* cls, PyObject* args)
{
    return instance();
}

PyObject* PyWindow::repr(PyWindowObject* self)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        return PyUnicode_FromString("<Window [no game engine]>");
    }
    
    if (game->isHeadless()) {
        return PyUnicode_FromString("<Window [headless mode]>");
    }
    
    auto size = platformWindow(game).size();
    
    return PyUnicode_FromFormat("<Window %dx%d>", size.x, size.y);
}

// Property getters and setters

PyObject* PyWindow::get_resolution(PyWindowObject* self, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
        return NULL;
    }
    
    if (game->isHeadless()) {
        // Return headless renderer size
        return Py_BuildValue("(ii)", 1024, 768);  // Default headless size
    }
    
    auto size = platformWindow(game).size();
    return Py_BuildValue("(ii)", size.x, size.y);
}

int PyWindow::set_resolution(PyWindowObject* self, PyObject* value, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
        return -1;
    }
    
    if (game->isHeadless()) {
        PyErr_SetString(PyExc_RuntimeError, "Cannot change resolution in headless mode");
        return -1;
    }
    
    int width, height;
    if (!PyArg_ParseTuple(value, "ii", &width, &height)) {
        PyErr_SetString(PyExc_TypeError, "Resolution must be a tuple of two integers (width, height)");
        return -1;
    }
    
    if (width <= 0 || height <= 0) {
        PyErr_SetString(PyExc_ValueError, "Resolution dimensions must be positive");
        return -1;
    }
    
    auto& window = platformWindow(game);
    
    // #757: the window keeps its style (a fullscreen window changes its video mode), and the
    // backend keeps its vsync and frame limit.
    mcrf::platform::WindowDesc desc;
    desc.size = mcrf::Vector2u(width, height);
    desc.title = game->getWindowTitle();
    desc.style = window.style();
    if (!windowCall([&] { window.create(desc); })) return -1;
    return 0;
}

PyObject* PyWindow::get_fullscreen(PyWindowObject* self, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
        return NULL;
    }
    
    if (game->isHeadless()) {
        Py_RETURN_FALSE;
    }
    
    // #757: the style the window was created with, never a guess from its size.
    return PyBool_FromLong(platformWindow(game).style() == mcrf::platform::WindowStyle::Fullscreen);
}

int PyWindow::set_fullscreen(PyWindowObject* self, PyObject* value, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
        return -1;
    }
    
    if (game->isHeadless()) {
        PyErr_SetString(PyExc_RuntimeError, "Cannot change fullscreen in headless mode");
        return -1;
    }
    
    if (!PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "Fullscreen must be a boolean");
        return -1;
    }
    
    mcrf::EngineWindow* ew = windowOf(self);
    if (!ew) return -1;
    const int fullscreen_truth = PyObject_IsTrue(value);
    if (fullscreen_truth < 0) return -1;
    bool fullscreen = fullscreen_truth != 0;
    auto& window = platformWindow(game);
    const bool is_fullscreen = window.style() == mcrf::platform::WindowStyle::Fullscreen;
    if (fullscreen == is_fullscreen) return 0;
    mcrf::platform::WindowDesc desc;
    desc.title = game->getWindowTitle();
    if (fullscreen) {
        // #757: leaving fullscreen goes back to this style and size.
        ew->windowed_style = window.style();
        ew->windowed_size = window.size();
        desc.style = mcrf::platform::WindowStyle::Fullscreen;
    } else {
        desc.style = ew->windowed_style;
        desc.size = ew->windowed_size;
    }
    if (!windowCall([&] {
            if (fullscreen) desc.size = mcrf::platform::desktopSize();
            window.create(desc);
        }))
        return -1;
    return 0;
}

PyObject* PyWindow::get_vsync(PyWindowObject* self, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
        return NULL;
    }
    
    if (!game->isHeadless()) return PyBool_FromLong(platformWindow(game).vsync());   // #757
    return PyBool_FromLong(game->getVSync());
}

int PyWindow::set_vsync(PyWindowObject* self, PyObject* value, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
        return -1;
    }
    
    if (game->isHeadless()) {
        PyErr_SetString(PyExc_RuntimeError, "Cannot change vsync in headless mode");
        return -1;
    }
    
    if (!PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "vsync must be a boolean");
        return -1;
    }
    
    const int vsync_truth = PyObject_IsTrue(value);
    if (vsync_truth < 0) return -1;
    bool vsync = vsync_truth != 0;
    game->setVSync(vsync);
    
    return 0;
}

PyObject* PyWindow::get_title(PyWindowObject* self, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
        return NULL;
    }
    
    const std::string& title = game->getWindowTitle();
    return PyUnicode_FromStringAndSize(title.data(), title.size());
}

int PyWindow::set_title(PyWindowObject* self, PyObject* value, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
        return -1;
    }
    
    // Headless keeps the title too (setWindowTitle skips the missing window), so
    // it reads back what was set.
    const char* title = PyUnicode_AsUTF8(value);
    if (!title) {
        PyErr_SetString(PyExc_TypeError, "Title must be a string");
        return -1;
    }
    
    game->setWindowTitle(title);
    
    return 0;
}

// #732 S1 (Q3): a window is shown at its first frame unless hidden first; show() / visible = True
// map it now. Headless the value is only kept (Q10).
PyObject* PyWindow::get_visible(PyWindowObject* self, void* closure)
{
    mcrf::EngineWindow* w = windowOf(self);
    if (!w) return NULL;
    if (!w->platform) return PyBool_FromLong(w->visible);
    bool v = false;
    if (!onDeviceThread("Window.visible", [&] { v = w->platform->visible(); return true; })) return NULL;
    return PyBool_FromLong(v);
}

static int apply_visible(mcrf::EngineWindow& w, bool visible)
{
    if (w.platform && !onDeviceThread("Window.visible",
                                      [&] { w.platform->setVisible(visible); return true; }))
        return -1;
    w.visible = visible;
    return 0;
}

int PyWindow::set_visible(PyWindowObject* self, PyObject* value, void* closure)
{
    mcrf::EngineWindow* w = windowOf(self);
    if (!w) return -1;
    if (!value || !PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "visible must be a bool");
        return -1;
    }
    return apply_visible(*w, value == Py_True);
}

PyObject* PyWindow::show(PyWindowObject* self, PyObject* args)
{
    mcrf::EngineWindow* w = windowOf(self);
    if (!w || apply_visible(*w, true) < 0) return NULL;
    Py_RETURN_NONE;
}

PyObject* PyWindow::hide(PyWindowObject* self, PyObject* args)
{
    mcrf::EngineWindow* w = windowOf(self);
    if (!w || apply_visible(*w, false) < 0) return NULL;
    Py_RETURN_NONE;
}

// #732 S1: the boolean styles. One table: the property, the capability a request needs (and for
// which value), where headless keeps it, the platform's setter, and the applied state it reads.
struct StyleProp {
    const char* name;
    const char* capability;
    bool needs_capability_when;
    bool mcrf::EngineWindow::*stored;
    void (mcrf::platform::Window::*set)(bool);
    bool mcrf::platform::WindowStyleState::*applied;
};

static const StyleProp kBorderless{"borderless", "window_borderless", true,
    &mcrf::EngineWindow::borderless, &mcrf::platform::Window::setBorderless,
    &mcrf::platform::WindowStyleState::borderless};
static const StyleProp kTransparent{"transparent", "window_transparent", true,
    &mcrf::EngineWindow::transparent, &mcrf::platform::Window::setTransparent,
    &mcrf::platform::WindowStyleState::transparent};
static const StyleProp kAlwaysOnTop{"always_on_top", "window_always_on_top", true,
    &mcrf::EngineWindow::always_on_top, &mcrf::platform::Window::setAlwaysOnTop,
    &mcrf::platform::WindowStyleState::always_on_top};
static const StyleProp kSkipTaskbar{"skip_taskbar", "window_skip_taskbar", true,
    &mcrf::EngineWindow::skip_taskbar, &mcrf::platform::Window::setSkipTaskbar,
    &mcrf::platform::WindowStyleState::skip_taskbar};
static const StyleProp kFocusable{"focusable", "window_unfocusable", false,
    &mcrf::EngineWindow::focusable, &mcrf::platform::Window::setFocusable,
    &mcrf::platform::WindowStyleState::focusable};

// Q4: a request the platform cannot honour raises the capability's why() sentence.
static bool require_capability(const char* capability)
{
    try {
        const std::string why = mcrf::capabilities::why(capability);
        if (why.empty()) return true;
        PyErr_SetString(PyExc_RuntimeError, why.c_str());
    } catch (const std::exception& e) {
        PyErr_SetString(PyExc_RuntimeError, e.what());
    }
    return false;
}

PyObject* PyWindow::get_style(PyWindowObject* self, void* closure)
{
    const StyleProp& prop = *static_cast<const StyleProp*>(closure);
    mcrf::EngineWindow* w = windowOf(self);
    if (!w) return NULL;
    if (!w->platform) return PyBool_FromLong(w->*prop.stored);
    bool v = false;
    if (!onDeviceThread(std::string("Window.") + prop.name,
                        [&] { v = w->platform->applied().*prop.applied; return true; }))
        return NULL;
    return PyBool_FromLong(v);
}

int PyWindow::set_style(PyWindowObject* self, PyObject* value, void* closure)
{
    const StyleProp& prop = *static_cast<const StyleProp*>(closure);
    mcrf::EngineWindow* w = windowOf(self);
    if (!w) return -1;
    if (!value || !PyBool_Check(value)) {
        PyErr_Format(PyExc_TypeError, "%s must be a bool", prop.name);
        return -1;
    }
    const bool v = value == Py_True;
    if (w->platform) {
        // On the device thread: a re-create (skip_taskbar, transparent off X11) destroys and makes
        // an SDL window and moves the GL context.
        const bool ok = onDeviceThread(std::string("Window.") + prop.name, [&] {
            if (w->platform->applied().*prop.applied == v) return true;
            if (v == prop.needs_capability_when && !require_capability(prop.capability)) return false;
            (w->platform.get()->*prop.set)(v);
            return true;
        });
        if (!ok) return -1;
    }
    w->*prop.stored = v;
    return 0;
}

// #732 S1: Window.pos, desktop coordinates.
PyObject* PyWindow::get_pos(PyWindowObject* self, void* closure)
{
    mcrf::EngineWindow* w = windowOf(self);
    if (!w) return NULL;
    mcrf::Vector2i p = w->position;
    if (w->platform && !onDeviceThread("Window.pos", [&] { p = w->platform->position(); return true; }))
        return NULL;
    return PyObject_CallFunction((PyObject*)&mcrfpydef::PyVectorType, "ff", float(p.x), float(p.y));
}

int PyWindow::set_pos(PyWindowObject* self, PyObject* value, void* closure)
{
    mcrf::EngineWindow* w = windowOf(self);
    if (!w) return -1;
    if (!value) {
        PyErr_SetString(PyExc_AttributeError, "cannot delete pos");
        return -1;
    }
    mcrf::Vector2f v;
    if (!mcrf::to_vector2f(value, v, "pos")) return -1;
    if (!std::isfinite(v.x) || !std::isfinite(v.y) || std::fabs(v.x) > 1e9f || std::fabs(v.y) > 1e9f) {
        PyErr_SetString(PyExc_ValueError, "pos must be finite desktop coordinates");
        return -1;
    }
    const mcrf::Vector2i p(int(std::lround(v.x)), int(std::lround(v.y)));
    if (w->platform && !onDeviceThread("Window.pos", [&] {
            if (!require_capability("window_position")) return false;
            w->platform->setPosition(p);
            return true;
        }))
        return -1;
    w->position = p;
    return 0;
}

PyObject* PyWindow::get_work_area(PyWindowObject* self, void* closure)
{
    mcrf::EngineWindow* w = windowOf(self);
    if (!w) return NULL;
    if (!w->platform) Py_RETURN_NONE;   // headless: no display, no work area
    mcrf::IntRect r;
    if (!onDeviceThread("Window.work_area", [&] { r = w->platform->workArea(); return true; })) return NULL;
    return Py_BuildValue("(iiii)", r.left, r.top, r.width, r.height);
}

PyObject* PyWindow::get_framerate_limit(PyWindowObject* self, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
        return NULL;
    }
    
    if (!game->isHeadless()) return PyLong_FromLong(platformWindow(game).framerateLimit());   // #757
    return PyLong_FromLong(game->getFramerateLimit());
}

int PyWindow::set_framerate_limit(PyWindowObject* self, PyObject* value, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
        return -1;
    }
    
    if (game->isHeadless()) {
        // Silently ignore in headless mode
        return 0;
    }
    
    long limit = PyLong_AsLong(value);
    if (PyErr_Occurred()) {
        PyErr_SetString(PyExc_TypeError, "framerate_limit must be an integer");
        return -1;
    }
    
    if (limit < 0) {
        PyErr_SetString(PyExc_ValueError, "framerate_limit must be non-negative (0 for unlimited)");
        return -1;
    }
    
    game->setFramerateLimit(limit);
    
    return 0;
}

// Methods

PyObject* PyWindow::center(PyWindowObject* self, PyObject* args)
{
    mcrf::EngineWindow* w = windowOf(self);
    if (!w) return NULL;
    if (!w->platform) {
        PyErr_SetString(PyExc_RuntimeError, "Cannot center window in headless mode");
        return NULL;
    }
    // #788: centred on the usable area of the display the window is on (Window.work_area's
    // source), not the primary display's whole size.
    mcrf::Vector2i p;
    if (!onDeviceThread("Window.center()", [&] {
            if (!require_capability("window_position")) return false;
            const mcrf::IntRect area = w->platform->workArea();
            // size() is pixels, work_area points: equal while we never set
            // SDL_WINDOW_HIGH_PIXEL_DENSITY; the proper fix belongs to the macOS backend.
            const mcrf::Vector2u size = w->platform->size();
            p = {area.left + (area.width - int(size.x)) / 2,
                 area.top + (area.height - int(size.y)) / 2};
            w->platform->setPosition(p);
            return true;
        }))
        return NULL;
    w->position = p;
    Py_RETURN_NONE;
}

PyObject* PyWindow::screenshot(PyWindowObject* self, PyObject* args, PyObject* kwds)
{
    static const char* keywords[] = {"filename", NULL};
    const char* filename = nullptr;
    
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|s", const_cast<char**>(keywords), &filename)) {
        return NULL;
    }
    
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
        return NULL;
    }
    
    // #451: a headless render target is created on first use, which needs a display
    if (!mcrf::require_display_py("Window.screenshot()")) return NULL;
    mcrf::EngineWindow* w = windowOf(self);   // #732 S5a: this window's frame
    if (!w) return NULL;
    mcrf::Image screenshot;
    if (!game->captureFrame(*w, screenshot)) return NULL;  // #568: same rule as automation.screenshot()

    // Save to file if filename provided
    if (filename) {
        std::string why;
        if (!screenshot.saveToFile(filename, &why)) {
            PyErr_Format(PyExc_IOError, "Failed to save screenshot: %s", why.c_str());
            return NULL;
        }
        Py_RETURN_NONE;
    }
    
    // Otherwise return as bytes
    return PyBytes_FromStringAndSize((const char*)screenshot.pixels(), (Py_ssize_t)screenshot.byteSize());
}

PyObject* PyWindow::get_game_resolution(PyWindowObject* self, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
        return NULL;
    }
    
    auto resolution = game->getGameResolution();
    return Py_BuildValue("(ii)", resolution.x, resolution.y);
}

int PyWindow::set_game_resolution(PyWindowObject* self, PyObject* value, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
        return -1;
    }
    
    int width, height;
    if (!PyArg_ParseTuple(value, "ii", &width, &height)) {
        PyErr_SetString(PyExc_TypeError, "game_resolution must be a tuple of two integers (width, height)");
        return -1;
    }
    
    if (width <= 0 || height <= 0) {
        PyErr_SetString(PyExc_ValueError, "Game resolution dimensions must be positive");
        return -1;
    }
    
    game->setGameResolution(width, height);
    return 0;
}

PyObject* PyWindow::get_scaling_mode(PyWindowObject* self, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
        return NULL;
    }
    
    return PyUnicode_FromString(game->getViewportModeString().c_str());
}

int PyWindow::set_scaling_mode(PyWindowObject* self, PyObject* value, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
        return -1;
    }
    
    const char* mode_str = PyUnicode_AsUTF8(value);
    if (!mode_str) {
        PyErr_SetString(PyExc_TypeError, "scaling_mode must be a string");
        return -1;
    }
    
    GameEngine::ViewportMode mode;
    if (strcmp(mode_str, "center") == 0) {
        mode = GameEngine::ViewportMode::Center;
    } else if (strcmp(mode_str, "stretch") == 0) {
        mode = GameEngine::ViewportMode::Stretch;
    } else if (strcmp(mode_str, "fit") == 0) {
        mode = GameEngine::ViewportMode::Fit;
    } else {
        PyErr_SetString(PyExc_ValueError, "scaling_mode must be 'center', 'stretch', or 'fit'");
        return -1;
    }
    
    game->setViewportMode(mode);
    return 0;
}

// #496 - Developer-tool hotkeys. Key (or None for no hotkey), runtime-changeable.
static PyObject* devkey_get(mcrf::Key k)
{
    if (k == mcrf::Key::Unknown) Py_RETURN_NONE;
    return PyKey::get_enum_member(static_cast<int>(k));
}

// `other`/`other2` are the keys the other tools use: two tools can't share one hotkey.
static int devkey_set(PyObject* value, mcrf::Key other, mcrf::Key other2,
                      const char* what,
                      mcrf::Key* out)
{
    if (value == NULL) {
        PyErr_Format(PyExc_AttributeError, "cannot delete %s; set it to None for no hotkey", what);
        return -1;
    }
    if (value == Py_None) {
        *out = mcrf::Key::Unknown;
        return 0;
    }
    mcrf::Key k;
    if (!PyKey::from_arg(value, &k)) return -1;
    if (k == mcrf::Key::Unknown) {
        PyErr_Format(PyExc_ValueError, "%s: Key.UNKNOWN is not a key; use None for no hotkey", what);
        return -1;
    }
    if (k == other || k == other2) {
        PyErr_Format(PyExc_ValueError, "%s: that key already toggles another developer tool", what);
        return -1;
    }
    *out = k;
    return 0;
}

PyObject* PyWindow::get_console_key(PyWindowObject* self, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) { PyErr_SetString(PyExc_RuntimeError, "No game engine initialized"); return NULL; }
    return devkey_get(game->getConsoleKey());
}

int PyWindow::set_console_key(PyWindowObject* self, PyObject* value, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) { PyErr_SetString(PyExc_RuntimeError, "No game engine initialized"); return -1; }
    mcrf::Key k;
    if (devkey_set(value, game->getExplorerKey(), game->getProfilerKey(), "console_key", &k) < 0) return -1;
    game->setConsoleKey(k);
    return 0;
}

PyObject* PyWindow::get_explorer_key(PyWindowObject* self, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) { PyErr_SetString(PyExc_RuntimeError, "No game engine initialized"); return NULL; }
    return devkey_get(game->getExplorerKey());
}

int PyWindow::set_explorer_key(PyWindowObject* self, PyObject* value, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) { PyErr_SetString(PyExc_RuntimeError, "No game engine initialized"); return -1; }
    mcrf::Key k;
    if (devkey_set(value, game->getConsoleKey(), game->getProfilerKey(), "explorer_key", &k) < 0) return -1;
    game->setExplorerKey(k);
    return 0;
}

PyObject* PyWindow::get_profiler_key(PyWindowObject* self, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) { PyErr_SetString(PyExc_RuntimeError, "No game engine initialized"); return NULL; }
    return devkey_get(game->getProfilerKey());
}

int PyWindow::set_profiler_key(PyWindowObject* self, PyObject* value, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) { PyErr_SetString(PyExc_RuntimeError, "No game engine initialized"); return -1; }
    mcrf::Key k;
    if (devkey_set(value, game->getConsoleKey(), game->getExplorerKey(), "profiler_key", &k) < 0) return -1;
    game->setProfilerKey(k);
    return 0;
}

// #591 - Focus callbacks: a callable taking no arguments, or None.
static int focus_cb_set(PyObject* value, const char* what, PyObject** slot)
{
    if (value == NULL) {
        PyErr_Format(PyExc_AttributeError, "cannot delete %s; set it to None for no callback", what);
        return -1;
    }
    if (value == Py_None) {
        Py_CLEAR(*slot);
        return 0;
    }
    if (!PyCallable_Check(value)) {
        PyErr_Format(PyExc_TypeError, "%s must be callable or None, not %.200s",
                     what, Py_TYPE(value)->tp_name);
        return -1;
    }
    Py_XSETREF(*slot, Py_NewRef(value));
    return 0;
}

PyObject* PyWindow::get_on_focus(PyWindowObject* self, void* closure)
{
    mcrf::EngineWindow* w = windowOf(self);
    if (!w) return NULL;
    return Py_NewRef(w->on_focus ? w->on_focus : Py_None);
}

int PyWindow::set_on_focus(PyWindowObject* self, PyObject* value, void* closure)
{
    mcrf::EngineWindow* w = windowOf(self);
    if (!w) return -1;
    return focus_cb_set(value, "on_focus", &w->on_focus);
}

PyObject* PyWindow::get_on_unfocus(PyWindowObject* self, void* closure)
{
    mcrf::EngineWindow* w = windowOf(self);
    if (!w) return NULL;
    return Py_NewRef(w->on_unfocus ? w->on_unfocus : Py_None);
}

int PyWindow::set_on_unfocus(PyWindowObject* self, PyObject* value, void* closure)
{
    mcrf::EngineWindow* w = windowOf(self);
    if (!w) return -1;
    return focus_cb_set(value, "on_unfocus", &w->on_unfocus);
}

PyObject* PyWindow::get_focused(PyWindowObject* self, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) { PyErr_SetString(PyExc_RuntimeError, "No game engine initialized"); return NULL; }
    return PyBool_FromLong(game->isWindowFocused());
}

void PyWindow::call_focus_callback(mcrf::EngineWindow& window, bool gained)
{
    PyObject* slot = gained ? window.on_focus : window.on_unfocus;
    if (!slot) return;
    mcrf::PyRef cb(Py_NewRef(slot));   // the callback may replace or clear itself
    mcrf::PyRef r(PyObject_CallNoArgs(cb.get()));
    if (!r) mcrf::print_callback_error(gained ? "Window.on_focus" : "Window.on_unfocus");
}

// #731 B6: Window.scene. mcrfpy.current_scene calls these two on the main window.
PyObject* PyWindow::get_scene(PyWindowObject* self, void* closure)
{
    mcrf::EngineWindow* w = windowOf(self);
    if (!w) return NULL;
    return PySceneClass::scene_of(*w);
}

// #725: mcrfpy.transition calls this on the main window.
PyObject* PyWindow::get_transition(PyWindowObject* self, void* closure)
{
    mcrf::EngineWindow* w = windowOf(self);
    if (!w) return NULL;
    return PySceneTransition::of(*w);
}

int PyWindow::set_scene(PyWindowObject* self, PyObject* value, void* closure)
{
    mcrf::EngineWindow* w = windowOf(self);
    if (!w) return -1;
    return PySceneClass::set_scene_of(*w, value);
}

// Property definitions
PyGetSetDef PyWindow::getsetters[] = {
    {"scene", (getter)get_scene, (setter)set_scene,
     MCRF_PROPERTY(scene, "The scene this window shows (Scene | None). None until a Python Scene "
         "is shown. Assign a Scene object, or a registered scene's name as a string, to switch to it "
         "with the default transition (mcrfpy.default_transition). mcrfpy.current_scene is "
         "mcrfpy.window.scene, and Scene.activate() shows the scene in this, the main, window. "
         "During a transition it is still the scene being left; Window.transition has the target."), NULL},
    {"transition", (getter)get_transition, NULL,
     MCRF_PROPERTY(transition, "(SceneTransition | None, read-only) This window's scene transition in "
         "progress: its target scene, duration and elapsed seconds. None when there is none. "
         "mcrfpy.transition is mcrfpy.window.transition."), NULL},
    {"resolution", (getter)get_resolution, (setter)set_resolution,
     MCRF_PROPERTY(resolution, "The window's size in pixels (tuple[int, int]): (width, height). Setting it resizes the window and keeps its style (a fullscreen window changes its video mode), vsync and framerate_limit."), NULL},
    {"fullscreen", (getter)get_fullscreen, (setter)set_fullscreen,
     MCRF_PROPERTY(fullscreen, "Whether the window is fullscreen (bool). True makes it fullscreen at the desktop's size; False returns it to the style and size it had before. vsync and framerate_limit are kept."), NULL},
    {"vsync", (getter)get_vsync, (setter)set_vsync,
     MCRF_PROPERTY(vsync, "Vertical sync enabled state (bool). Prevents screen tearing but may limit framerate."), NULL},
    {"title", (getter)get_title, (setter)set_title,
     MCRF_PROPERTY(title, "Window title string (str). Displayed in the window title bar."), NULL},
    {"visible", (getter)get_visible, (setter)set_visible,
     MCRF_PROPERTY(visible, "Whether the window is shown (bool). A window is created hidden and shown at "
         "its first frame, so a startup script's changes never flash: True before then means 'shown at "
         "the first frame'. Setting True (or show()) shows it now; False (or hide()) hides it, also "
         "through its first frame. Hidden windows still process events. Headless the value is only kept."), NULL},
    {"borderless", (getter)get_style, (setter)set_style,
     MCRF_PROPERTY(borderless, "Whether the window has no border or title bar (bool). Default False. "
         "Reads what the window system did. True raises RuntimeError when "
         "mcrfpy.capabilities.window_borderless is False (the message is its why()). Headless the value "
         "is only kept."), (void*)&kBorderless},
    {"transparent", (getter)get_style, (setter)set_style,
     MCRF_PROPERTY(transparent, "Whether the window may show the desktop through its pixels (bool). "
         "Default False: an opaque window is cleared to opaque black and marked opaque to the compositor. "
         "True: each frame starts from (0, 0, 0, 0) and the window holds premultiplied RGBA; its "
         "screenshots are straight alpha. "
         "On X11 it is a switch; on Windows setting it re-creates the native window in place (size, "
         "position, title and settings kept), invisibly before the first frame. True raises "
         "RuntimeError when mcrfpy.capabilities.window_transparent is False (X11 needs a compositing "
         "manager). Headless the value is only kept."), (void*)&kTransparent},
    {"always_on_top", (getter)get_style, (setter)set_style,
     MCRF_PROPERTY(always_on_top, "Whether the window stays above other windows (bool). Default False. "
         "True raises RuntimeError when mcrfpy.capabilities.window_always_on_top is False (X11 needs a "
         "window manager; native Wayland has no such protocol). Headless the value is only kept."),
     (void*)&kAlwaysOnTop},
    {"skip_taskbar", (getter)get_style, (setter)set_style,
     MCRF_PROPERTY(skip_taskbar, "Whether the window is left out of the taskbar and alt-tab (bool): a "
         "utility window. Default False. Changing it re-creates the native window in place (size, "
         "position, title and settings kept), invisibly before the first frame. True raises RuntimeError "
         "when mcrfpy.capabilities.window_skip_taskbar is False. Headless the value is only kept."),
     (void*)&kSkipTaskbar},
    {"focusable", (getter)get_style, (setter)set_style,
     MCRF_PROPERTY(focusable, "Whether the window takes the keyboard focus when clicked (bool). "
         "Default True. False raises RuntimeError when mcrfpy.capabilities.window_unfocusable is "
         "False (native Wayland). Headless the value is only kept."), (void*)&kFocusable},
    {"pos", (getter)get_pos, (setter)set_pos,
     MCRF_PROPERTY(pos, "The window's top-left corner in desktop coordinates (Vector). Settable "
         "(Vector or (x, y)); raises RuntimeError when mcrfpy.capabilities.window_position is False "
         "(native Wayland). Before the first frame it is where the window will appear. Desktop "
         "coordinates are points, not pixels, on a high-density display. Headless the value is only "
         "kept (default (0, 0))."), NULL},
    {"work_area", (getter)get_work_area, NULL,
     MCRF_PROPERTY(work_area, "The usable area of the window's display, without panels and docks "
         "(tuple[int, int, int, int] | None, read-only): (x, y, w, h) in desktop coordinates. None "
         "headless."), NULL},
    {"framerate_limit", (getter)get_framerate_limit, (setter)set_framerate_limit,
     MCRF_PROPERTY(framerate_limit, "Frame rate limit in FPS (int, 0 for unlimited). Caps maximum frame rate."), NULL},
    {"game_resolution", (getter)get_game_resolution, (setter)set_game_resolution,
     MCRF_PROPERTY(game_resolution, "The fixed game resolution (tuple[int, int]): (width, height). Enables resolution-independent rendering with scaling."), NULL},
    {"scaling_mode", (getter)get_scaling_mode, (setter)set_scaling_mode,
     MCRF_PROPERTY(scaling_mode, "Viewport scaling mode (str): 'center' (no scaling), 'stretch' (fill window), or 'fit' (maintain aspect ratio)."), NULL},
    {"on_focus", (getter)get_on_focus, (setter)set_on_focus,
     MCRF_PROPERTY(on_focus, "Called with no arguments when the window gains keyboard focus (Callable | None). "
         "Default None. Fires once per change: a focus event while already focused calls nothing. "
         "An exception from it follows the callback error rules (config.exit_on_exception). "
         "Headless, automation.gainFocus() delivers the event."), NULL},
    {"on_unfocus", (getter)get_on_unfocus, (setter)set_on_unfocus,
     MCRF_PROPERTY(on_unfocus, "Called with no arguments when the window loses keyboard focus (Callable | None), "
         "for example to pause the game. Default None. Fires once per change, after every key still held "
         "has had its RELEASED delivered (to the owner its press found), the mouse capture's releases "
         "are delivered and hover state is cleared; window.focused is already False during those releases. "
         "Headless, automation.loseFocus() delivers the event."), NULL},
    {"focused", (getter)get_focused, NULL,
     MCRF_PROPERTY(focused, "Whether the window has keyboard focus (bool, read-only), as the focus events "
         "last reported it. Windowed, it starts from the window system's answer when the window is "
         "created (it can start False, then on_focus fires once the window is given focus); "
         "headless starts True, and automation.loseFocus()/gainFocus() change it. On the web it is the "
         "page canvas's focus (the canvas has the keys): False while another element of the page has it. "
         "A RELEASED caused by focus loss (a key held then, the mouse capture's release) reads False, "
         "so `if action == RELEASED and not window.focused` tells it from a real release."), NULL},
    {"console_key", (getter)get_console_key, (setter)set_console_key,
     MCRF_PROPERTY(console_key, "Key that toggles the developer console (Key, or None for no hotkey). "
         "Default Key.GRAVE. Takes effect immediately; while it is a dev hotkey neither its key "
         "events nor the text it types reach on_key/on_text. The developer tools exist on every build "
         "(desktop and web); they are enabled by default with a window and disabled under --headless, "
         "where the key reaches the game. mcrfpy.set_dev_console(False) disables the tools and "
         "releases the key; set_dev_console(True) enables them headless too."), NULL},
    {"explorer_key", (getter)get_explorer_key, (setter)set_explorer_key,
     MCRF_PROPERTY(explorer_key, "Key that toggles the scene explorer (Key, or None for no hotkey). "
         "Default Key.F4. Same rules as console_key; the tools cannot share a key."), NULL},
    {"profiler_key", (getter)get_profiler_key, (setter)set_profiler_key,
     MCRF_PROPERTY(profiler_key, "Key that toggles the profiler overlay (Key, or None for no hotkey). "
         "Default Key.F3. Same rules as console_key; the tools cannot share a key. Works wherever "
         "there is a window, desktop and web; headless has no overlay, so the key always reaches "
         "the game there."), NULL},
    {NULL}
};

// Method definitions
PyMethodDef PyWindow::methods[] = {
    {"get", (PyCFunction)PyWindow::get, METH_VARARGS | METH_CLASS,
     MCRF_METHOD(Window, get,
         MCRF_SIG("()", "Window"),
         MCRF_DESC("Get the main window (mcrfpy.window)."),
         MCRF_RETURNS("Window: The main window")
         MCRF_NOTE("This is a class method. Call as Window.get(). The main window is the only one in this version.")
     )},
    {"show", (PyCFunction)PyWindow::show, METH_NOARGS,
     MCRF_METHOD(Window, show,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Show the window now, before its first frame if that has not come yet (visible = True)."),
         MCRF_RETURNS("None")
     )},
    {"hide", (PyCFunction)PyWindow::hide, METH_NOARGS,
     MCRF_METHOD(Window, hide,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Hide the window (visible = False); it stays hidden through its first frame."),
         MCRF_RETURNS("None")
     )},
    {"center", (PyCFunction)PyWindow::center, METH_NOARGS,
     MCRF_METHOD(Window, center,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Center the window in the usable area (work_area) of the display it is on."),
         MCRF_RETURNS("None")
         MCRF_RAISES("RuntimeError", "headless, or the platform cannot position windows (capabilities.why('window_position'))")
         MCRF_NOTE("Has no effect when fullscreen.")
     )},
    {"screenshot", (PyCFunction)PyWindow::screenshot, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Window, screenshot,
         MCRF_SIG("(filename: str = None)", "bytes | None"),
         MCRF_DESC("Render the current state and capture it at the window's resolution."),
         MCRF_ARGS_START
         MCRF_ARG("filename", "Optional path to save screenshot. If omitted, returns raw RGBA bytes.")
         MCRF_RETURNS("bytes | None: Raw RGBA pixel data if no filename given, otherwise None after saving")
         MCRF_NOTE("Taken at the actual window resolution (headless: the game resolution). Draw, then capture: every call renders the scene as it is at that moment into an offscreen target and saves that, synchronously, wherever it is called -- inside a Timer or other callback or outside one, headless or windowed alike. A capture inside a callback includes that callback's changes so far; two calls with a change in between give two different images. It advances no simulation time and does not touch the window; the profiler overlay and the developer tools (the engine overlay) are not in it. Each call costs one render. Raises RuntimeError if called while a frame is being rendered (e.g. from a warnings hook): there is no complete frame yet.")
     )},
    {NULL}
};