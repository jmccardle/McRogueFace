#include "PyWindow.h"
#include "PyKey.h"
#include "Display.h"
#include "PyWrap.h"
#include "GameEngine.h"
#include "McRFPy_API.h"
#include "McRFPy_Doc.h"
#include "Common.h"
#include "platform/Platform.h"  // #755: the window is the platform backend's
#include "PySceneObject.h"      // #731 B6: Window.scene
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

PyObject* PyWindow::get_visible(PyWindowObject* self, void* closure)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
        return NULL;
    }
    
    if (game->isHeadless()) {
        Py_RETURN_FALSE;
    }
    
    bool visible = platformWindow(game).isOpen();  // Best approximation
    
    return PyBool_FromLong(visible);
}

int PyWindow::set_visible(PyWindowObject* self, PyObject* value, void* closure)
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
    
    if (!PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "visible must be a boolean");
        return -1;
    }
    
    const int visible_truth = PyObject_IsTrue(value);
    if (visible_truth < 0) return -1;
    bool visible = visible_truth != 0;
    platformWindow(game).setVisible(visible);
    
    return 0;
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
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
        return NULL;
    }
    
    if (game->isHeadless()) {
        PyErr_SetString(PyExc_RuntimeError, "Cannot center window in headless mode");
        return NULL;
    }
    
    auto& window = platformWindow(game);
    auto size = window.size();
    auto desktop = mcrf::platform::desktopSize();
    
    int x = (desktop.x - size.x) / 2;
    int y = (desktop.y - size.y) / 2;
    
    window.setPosition(mcrf::Vector2i(x, y));
    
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
         "mcrfpy.window.scene, and Scene.activate() shows the scene in this, the main, window."), NULL},
    {"resolution", (getter)get_resolution, (setter)set_resolution,
     MCRF_PROPERTY(resolution, "Window resolution as (width, height) tuple. Setting it resizes the window and keeps its style (a fullscreen window changes its video mode), vsync and framerate_limit."), NULL},
    {"fullscreen", (getter)get_fullscreen, (setter)set_fullscreen,
     MCRF_PROPERTY(fullscreen, "Whether the window is fullscreen (bool). True makes it fullscreen at the desktop's size; False returns it to the style and size it had before. vsync and framerate_limit are kept."), NULL},
    {"vsync", (getter)get_vsync, (setter)set_vsync,
     MCRF_PROPERTY(vsync, "Vertical sync enabled state (bool). Prevents screen tearing but may limit framerate."), NULL},
    {"title", (getter)get_title, (setter)set_title,
     MCRF_PROPERTY(title, "Window title string (str). Displayed in the window title bar."), NULL},
    {"visible", (getter)get_visible, (setter)set_visible,
     MCRF_PROPERTY(visible, "Window visibility state (bool). Hidden windows still process events."), NULL},
    {"framerate_limit", (getter)get_framerate_limit, (setter)set_framerate_limit,
     MCRF_PROPERTY(framerate_limit, "Frame rate limit in FPS (int, 0 for unlimited). Caps maximum frame rate."), NULL},
    {"game_resolution", (getter)get_game_resolution, (setter)set_game_resolution,
     MCRF_PROPERTY(game_resolution, "Fixed game resolution as (width, height) tuple. Enables resolution-independent rendering with scaling."), NULL},
    {"scaling_mode", (getter)get_scaling_mode, (setter)set_scaling_mode,
     MCRF_PROPERTY(scaling_mode, "Viewport scaling mode (str): 'center' (no scaling), 'stretch' (fill window), or 'fit' (maintain aspect ratio)."), NULL},
    {"on_focus", (getter)get_on_focus, (setter)set_on_focus,
     MCRF_PROPERTY(on_focus, "Called with no arguments when the window gains keyboard focus (Callable | None). "
         "Default None. Fires once per change: a focus event while already focused calls nothing. "
         "An exception from it follows the callback error rules (config.exit_on_exception). "
         "Headless, automation.gainFocus() delivers the event."), NULL},
    {"on_unfocus", (getter)get_on_unfocus, (setter)set_on_unfocus,
     MCRF_PROPERTY(on_unfocus, "Called with no arguments when the window loses keyboard focus (Callable | None), "
         "for example to pause the game. Default None. Fires once per change, after hover state "
         "is cleared and held keys are forgotten. Headless, automation.loseFocus() delivers the event."), NULL},
    {"focused", (getter)get_focused, NULL,
     MCRF_PROPERTY(focused, "Whether the window has keyboard focus (bool, read-only), as the focus events "
         "last reported it. Windowed, it starts from the window system's answer when the window is "
         "created (it can start False, then on_focus fires once the window is given focus); "
         "headless starts True, and automation.loseFocus()/gainFocus() change it."), NULL},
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
    {"center", (PyCFunction)PyWindow::center, METH_NOARGS,
     MCRF_METHOD(Window, center,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Center the window on the screen."),
         MCRF_RETURNS("None")
         MCRF_NOTE("Only works in windowed mode. Has no effect when fullscreen or in headless mode.")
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