#include "WidgetClock.h"  // #730
#include "GameEngine.h"
#include "render/text/Font.h"
#include "render/DeviceFactory.h"
#include "render/Texture.h"  // #755: the device registry
#include "TerminalLayer.h"  // #550: blink clock
#include "3d/Viewport3D.h"  // #634: Viewport3D::updateAll
#include "Display.h"
#include "ActionCode.h"
#include <sys/stat.h>
#include "McRFPy_API.h"
#include "PyScene.h"
#include "Resources.h"
#include "Animation.h"
#include "UIParticleEmitter.h"
#include "Timer.h"
#include "BenchmarkLogger.h"
#include <cmath>
#include <optional>
#include <stdexcept>
#include <Python.h>
#include "Audio.h"
#include "PyKey.h"
#include "PyWindow.h"  // #591: focus callbacks
#include "InputRouter.h"  // #730
#include "ViewMapping.h"  // #730
#include "PyWrap.h"      // #755 S5: mcrf::PyRef
#include "UIFrame.h"     // #730: the engine overlay's root
#include "PyTray.h"     // #732 S4a: tray clicks and close at exit
#ifdef __EMSCRIPTEN__
#include <emscripten/html5.h>
#endif

// #755: the raw event's kinds, as GameEngine's event steps read them.
using RawType = mcrf::platform::RawEvent::Type;

namespace {
// #556: the frame lock to close when the clock's owner thread ends, set by
// closeFrameLockForShutdown() when the exiting main thread is not the owner. Under its
// mutex, which the engine's destructor takes to withdraw it, so a thread ending after
// the engine is gone finds nothing.
std::mutex deferred_close_mtx;
FrameLock* deferred_close = nullptr;

// The scene the engine is on before Python activates one: it draws nothing (a cleared
// frame), has no actions and no Python wrapper (mcrfpy.current_scene is None for it).
// It replaced UITestScene, an old demo that drew test frames, a grid and a hint (#755).
class BootstrapScene : public Scene {
public:
    explicit BootstrapScene(GameEngine* g) : Scene(g) {}
    void update() override {}
    void doAction(std::string, std::string) override {}
    void render(mcrf::render::RenderContext&) override {}   // the frame pass cleared it
};
}


// #219 - FrameLock implementation for thread-safe UI updates

bool FrameLock::acquire() {
    bool granted = true;

    // #412 - THE GIL IS RELEASED BEFORE `mtx` IS TAKEN, AND RE-ACQUIRED ONLY AFTER IT
    // IS DROPPED. Do not reorder these; it is a lock-ordering constraint, not a
    // performance choice.
    //
    // The previous shape took `mtx` while still holding the GIL and then held `mtx`
    // across Py_END_ALLOW_THREADS (cv.wait re-locks the mutex before returning). With
    // two background threads that is a textbook ABBA inversion:
    //
    //   thread A: woken from cv.wait, HOLDS mtx, blocks acquiring the GIL
    //   thread B: HOLDS the GIL, blocks acquiring mtx
    //
    // Neither can proceed, and because one of them is holding the GIL the entire
    // interpreter stops with it -- the main thread, every timer, every other thread.
    // Verified by backtrace: A parked in take_gil() under FrameLock::acquire(),
    // B parked in pthread_mutex_lock() under FrameLock::acquire().
    //
    // It needed exactly two threads and no unusual usage; one thread never hit it,
    // which is why it survived until FrameLock got contention coverage (#395).
    //
    // With the GIL released for the whole critical section, no thread ever holds `mtx`
    // while blocking on the GIL, so the cycle cannot form. release() and openWindow()
    // take `mtx` while holding the GIL, but they never wait for the GIL, so they are
    // only ever the second edge -- and the other holders (this function and
    // closeWindow(), both GIL-free) release `mtx` inside cv.wait(), so they cannot
    // hold it for long either.
    Py_BEGIN_ALLOW_THREADS
    {
        std::unique_lock<std::mutex> lock(mtx);
        if (depth() > 0) {
            // Nested lock(): this thread is already a holder.
            active++;
        } else if (closed.load()) {
            granted = false;  // #556
        } else {
            // #410/#535 - EVERY non-nested arrival waits for the next openWindow(), even
            // if a window is open right now. A window serves exactly the threads that
            // were waiting when it opened (`eligible`). The old rule admitted a late
            // arrival while a window was open and not yet marked closing, so a thread that
            // released and re-acquired inside one window was served again by it: several
            // times per frame with a handful of threads even on an idle machine, and
            // without bound once the main thread was starved.
            const uint64_t my_epoch = epoch;
            waiting++;
            cv.wait(lock, [this, my_epoch]{ return epoch != my_epoch || closed.load(); });
            waiting--;
            if (epoch == my_epoch) {
                // Woken by shutdown(), not by a window (#556): refused.
                granted = false;
            } else {
                // Under `mtx`: closeWindow() sees the handoff from eligible to active as
                // a single step.
                eligible--;
                active++;
                admissions_total++;
            }
        }
    }
    Py_END_ALLOW_THREADS

    if (!granted) return false;
    depth()++;  // B7: this thread is now a holder; see heldByCurrentThread()
    return true;
}

void FrameLock::shutdown() {
    std::lock_guard<std::mutex> lock(mtx);
    closed.store(true);
    cv.notify_all();
}

void FrameLock::release() {
    std::unique_lock<std::mutex> lock(mtx);
    depth()--;  // B7: symmetric with acquire(); PyLockContext only ever pairs them
    active--;
    if (active == 0) {
        cv.notify_all();  // Wake up closeWindow() if it's waiting
    }
}

void FrameLock::openWindow(bool serve_tasks) {
    std::lock_guard<std::mutex> lock(mtx);
    serving = serve_tasks;   // #755 S5
    // #410 - every thread waiting right now arrived before this window and is owed
    // service in it; closeWindow() waits for exactly those (`eligible`).
    eligible = waiting.load();
    epoch++;
    windows_opened++;
    cv.notify_all();  // Wake up all waiting threads
}

void FrameLock::closeWindow() {
    std::unique_lock<std::mutex> lock(mtx);
    // Every non-nested arrival is deferred to the next window (see acquire()), so this
    // wait is bounded by the threads that were waiting when the window opened (plus
    // nested acquires of current holders): let them all enter, then let all holders finish.
    cv.wait(lock, [this]{ return eligible == 0 && active == 0; });
    serving = false;
}

// #755 S5: the device thread's half. A holder that posted a task is active, so the window
// cannot close before its task has run: no task is ever left behind.
FrameLock::DeviceTask* FrameLock::closeWindowOrTask() {
    std::unique_lock<std::mutex> lock(mtx);
    cv.wait(lock, [this]{ return !tasks.empty() || (eligible == 0 && active == 0); });
    if (!tasks.empty()) {
        DeviceTask* t = tasks.front();
        tasks.pop_front();
        return t;
    }
    serving = false;
    return nullptr;
}

void FrameLock::finished(DeviceTask* task) {
    std::lock_guard<std::mutex> lock(mtx);
    task->done = true;
    cv.notify_all();
}

bool FrameLock::post(DeviceTask* task) {
    std::lock_guard<std::mutex> lock(mtx);
    if (!serving) return false;
    tasks.push_back(task);
    cv.notify_all();
    return true;
}

void FrameLock::waitFor(DeviceTask* task) {
    std::unique_lock<std::mutex> lock(mtx);
    cv.wait(lock, [task]{ return task->done; });
}

GameEngine::GameEngine() : GameEngine(McRogueFaceConfig{})
{
}

GameEngine::GameEngine(const McRogueFaceConfig& cfg)
    : config(cfg), headless(cfg.headless)
{
    // #219 - Store main thread ID for lock() thread detection
    main_thread_id = std::this_thread::get_id();
    // #411 - A windowed engine's clock belongs to its display loop on this thread from the
    // start; headless leaves it unclaimed until the first step()/advance().
    if (!headless) claimClock();

    // #731 B6: window 0, the main window; everything below reads it.
    windows.push_back(std::make_unique<mcrf::EngineWindow>(0));
    // main window: the window the engine is made with
    mcrf::EngineWindow& w = mainWindow();

    // The engine font is loaded by loadEngineFont(), on first use (#451).
    Resources::game = this;

    // Ensure save/ directory exists for persistent game data
#ifndef __EMSCRIPTEN__
    // Desktop: create save/ in working directory (WASM uses IDBFS mount from JS).
    // Not for -c / -m, which run no game and may be run from any directory (#451).
    const bool runs_game = cfg.python_command.empty() && cfg.python_module.empty();
    struct stat st;
    if (runs_game && stat("save", &st) != 0) {
#ifdef _WIN32
        mkdir("save");
#else
        mkdir("save", 0755);
#endif
    }
#endif
    
    // Initialize rendering based on headless mode
    if (headless) {
        // #451: the render texture is created by the first frame that draws; until then
        // there is no target, and a process that never renders never needs a display.
    } else {
        w.platform = mcrf::platform::createWindow();   // #755
        mcrf::platform::WindowDesc desc;
        desc.title = w.title;
        desc.style = mcrf::platform::WindowStyle::Resizable;
#ifdef __EMSCRIPTEN__
        // Read actual canvas size from HTML template (may be fullscreen or layout-constrained)
        // gameResolution stays at its default (1024x768) - the viewport system maps it to the canvas
        int cw = 1024, ch = 768;
        emscripten_get_canvas_element_size("#canvas", &cw, &ch);
        desc.size = mcrf::Vector2u(cw, ch);
#else
        desc.size = mcrf::Vector2u(1024, 768);
#endif
        w.platform->create(desc);
        w.platform->setFramerateLimit(w.framerate_limit);
        w.input.focused = w.platform->hasFocus();   // #591: the events report changes from here on
    }

    // #755: the render device; #731 B6: the window's surface on it, the backbuffer its frames
    // go to: the window, or (headless) an offscreen buffer the device creates on the first draw
    // (#451), never here.
    render_device = mcrf::render::createDevice();
    mcrf::render::setCurrentDevice(render_device.get());   // this thread is the device thread
    w.surface = render_device->createSurface(w.platform.get(), w.offscreen_size);
    w.context = std::make_unique<mcrf::render::RenderContext>(*render_device, w.surface);

    w.updateViewport();
    w.scene = kBootstrapSceneName;
    scenes[kBootstrapSceneName] = std::make_shared<BootstrapScene>(this);

    McRFPy_API::game = this;
    mcrf::audio::configure(config.audio_enabled);  // #406: before any Python runs

    // The profiler overlay is made by the first press of its key (#648): that is where the
    // engine font is used, so a font that can't be loaded is reported there.
    
    // Only load game.py if no custom script/command/module/exec is specified
    bool should_load_game = config.script_path.empty() && 
                           config.python_command.empty() && 
                           config.python_module.empty() &&
                           config.exec_scripts.empty() &&
                           !config.interactive_mode &&
                           !config.python_mode;
    
    if (should_load_game) {
        if (!Py_IsInitialized()) {
            McRFPy_API::api_init_game(config);
        }
        McRFPy_API::executePyString("import mcrfpy");
        McRFPy_API::executeScript("scripts/game.py", /*main_script=*/true);
    }

    // Note: --exec scripts are NOT executed here.
    // They are executed via executeStartupScripts() after the final engine is set up.
    // This prevents double-execution when main.cpp creates multiple GameEngine instances.

    clock.restart();
    runtime.restart();
}

bool GameEngine::executeStartupScripts()
{
    // Execute any --exec scripts in order
    // This is called ONCE from main.cpp after the final engine is set up
    if (!config.exec_scripts.empty()) {
        if (!Py_IsInitialized()) {
            McRFPy_API::api_init_game(config);
        }
        McRFPy_API::executePyString("import mcrfpy");

        for (const auto& exec_script : config.exec_scripts) {
            std::cout << "Executing script: " << exec_script << std::endl;
            // A script that cannot be loaded ends the run (#580): carrying on without it
            // ran the game (or the headless sys.exit() check) for a script that never ran.
            // #581: so does one that raised (unless exceptions are to be continued past):
            // the later scripts never run, and the run ends with status 1.
            if (!McRFPy_API::executeScript(exec_script.string())) {
                if (McRFPy_API::shouldExit())
                    std::cerr << "mcrogueface: --exec script failed: " << exec_script.string()
                              << std::endl;
                return false;
            }
        }
        std::cout << "All --exec scripts completed" << std::endl;
    }
    return true;
}

void GameEngine::releasePythonReferences()
{
    // Animations first: they hold callbacks and (weakly) their targets in the scenes.
    AnimationManager::getInstance().clear();
    // A running timer and its wrapper keep each other alive (#251); stop() breaks that.
    auto stopped = std::move(timers);
    timers.clear();
    for (auto& [name, timer] : stopped) timer->stop();
    stopped.clear();
    // Moved out first: a scene's destructor runs Python (__del__ of what it held),
    // which must not find the map mid-clear.
    auto doomed = std::move(scenes);
    scenes.clear();
    doomed.clear();
    // #730: the developer tools' panels, then the engine overlay's content, after the scenes
    // (the overlay's root stays, and holds nothing); #731 B6: then the window's own Python
    // references (its focus callbacks, the pin on its mcrfpy.Window).
    for (auto& w : windows) {
        w->devtools.release();
        w->overlay.release();
        w->releasePython();
    }
}

GameEngine::~GameEngine()
{
    {   // #556: a clock-owner thread ending later must not reach this engine's lock
        std::lock_guard<std::mutex> g(deferred_close_mtx);
        if (deferred_close == &frameLock) deferred_close = nullptr;
    }
    cleanup();
    // scenes map uses shared_ptr, will clean up automatically
    scenes.clear();
    delete profilerOverlay;
    // #755: textures that outlive this engine (a static, a leaked wrapper) release nothing:
    // the device frees every texture when it is destroyed with the engine's members.
    if (mcrf::render::currentDevice() == render_device.get()) mcrf::render::setCurrentDevice(nullptr);
}

void GameEngine::cleanup()
{
    if (cleaned_up) return;
    cleaned_up = true;

    // #732 S4a: tray icons go first, while the window system is up (the run may end in _Exit,
    // which would leave the icon's files and its D-Bus registration behind).
    PyTray::closeAll();
    
    // Clear all animations first (RAII handles invalidation)
    AnimationManager::getInstance().clear();
    
    // Clear Python references before destroying C++ objects
    // Clear all timers (they hold Python callables)
    timers.clear();
    
    // Clear McRFPy_API's reference to this game engine
    if (McRFPy_API::game == this) {
        McRFPy_API::game = nullptr;
    }
    
    // #731 B6: each surface goes before its window (the SDL3 device's GL context moves off it).
    for (auto& w : windows) {
        if (render_device && w->surface) {
            try {
                render_device->destroySurface(w->surface);
            } catch (const std::exception& e) {
                std::cerr << "mcrogueface: internal error: destroying window " << w->id
                          << "'s render surface: " << e.what() << std::endl;
            }
            w->surface = {};
        }
        if (w->platform && w->platform->isOpen()) w->platform->close();
    }
}

// main window: mcrfpy.current_scene
Scene* GameEngine::currentScene() { return currentScene(mainWindow()); }
Scene* GameEngine::currentScene(mcrf::EngineWindow& w) { return scenes[w.scene].get(); }
Scene* GameEngine::getScene(const std::string& name) {
    auto it = scenes.find(name);
    return (it != scenes.end()) ? it->second.get() : nullptr;
}

std::shared_ptr<Scene> GameEngine::getSceneShared(const std::string& name) {
    auto it = scenes.find(name);
    return (it != scenes.end()) ? it->second : nullptr;
}

std::vector<std::string> GameEngine::getSceneNames() const {
    std::vector<std::string> names;
    names.reserve(scenes.size());
    for (const auto& [name, scene] : scenes) {
        if (name != kBootstrapSceneName) names.push_back(name);
    }
    return names;
}

void GameEngine::changeScene(std::string s)
{
    changeScene(s, TransitionType::None, 0.0f);
}

void GameEngine::changeScene(std::string sceneName, TransitionType transitionType, float duration)
{
    // main window: mcrfpy.current_scene / Scene.activate()
    changeScene(mainWindow(), std::move(sceneName), transitionType, duration);
}

void GameEngine::changeScene(mcrf::EngineWindow& w, std::string sceneName, TransitionType transitionType,
                             float duration)
{
    SceneTransition& transition = w.transition;   // #732 S5a: the window's
    if (scenes.find(sceneName) == scenes.end())
    {
        std::cout << "Attempted to change to a scene that doesn't exist (`" << sceneName << "`)" << std::endl;
        return;
    }
    
    // #379: a transition needs something to transition FROM. Until the first Python
    // scene is activated the engine sits on the internal bootstrap scene, which
    // is not a PyScene and has no Python wrapper -- so mcrfpy.current_scene reports None
    // for it. Because current_scene reports the OUTGOING scene until a transition
    // completes, fading from the bootstrap left current_scene as None for the whole
    // transition, right after the user had assigned it. Nothing meaningful to transition
    // from means change now.
    const bool have_outgoing_scene =
        !w.scene.empty() &&
        scenes.find(w.scene) != scenes.end() &&
        dynamic_cast<PyScene*>(scenes[w.scene].get()) != nullptr;

    if (transitionType == TransitionType::None || duration <= 0.0f || !have_outgoing_scene)
    {
        // Immediate scene change. It ends a transition in progress: that transition's
        // completion would otherwise replace this scene with its own target.
        transition.type = TransitionType::None;
        std::string old_scene = w.scene;
        if (sceneName != w.scene) leaveSceneInput(w);   // #730 (S9): while the old scene is current
        w.scene = sceneName;

        // Trigger Python scene lifecycle events
        McRFPy_API::triggerSceneChange(old_scene, sceneName);
        if (sceneName != old_scene) enterSceneInput(w);   // #730: its remembered focus
    }
    else
    {
        mcrf::require_display("a scene transition");  // #451: renders to two textures
        // #755 S5: the snapshots are drawn on the device thread (for a mcrfpy.lock() holder,
        // by the main thread while it waits). A C++ failure (the targets, #451) is rethrown
        // here; a Python one is handed to the callers as their std::runtime_error.
        const bool drawn = runOnDeviceThread("a scene transition", [&] {
            // Start transition with current game resolution
            transition.width = w.game_resolution.x;
            transition.height = w.game_resolution.y;
            transition.start(transitionType, w.scene, sceneName, duration, w.transparent);

            // Render current scene to texture (one world unit per pixel: the game resolution)
            drawCurrentScene(w, &transition.oldScene, mcrf::render::View::pixels(transition.oldScene.size()));

            // Change to new scene
            std::string old_scene = w.scene;
            w.scene = sceneName;

            // Render new scene to texture
            drawCurrentScene(w, &transition.newScene, mcrf::render::View::pixels(transition.newScene.size()));

            // Restore the scene
            w.scene = old_scene;
            return true;
        });
        if (!drawn) {
            std::string why = "scene transition failed";
            if (PyObject* e = PyErr_GetRaisedException()) {
                mcrf::PyRef text(PyObject_Str(e));
                const char* utf8 = text ? PyUnicode_AsUTF8(text.get()) : nullptr;
                if (utf8) why = utf8;
                PyErr_Clear();
                Py_DECREF(e);
            }
            throw std::runtime_error(why);
        }
    }
}
void GameEngine::quit() { running = false; }
void GameEngine::setPause(bool p) { paused = p; }
// Loads Resources::font, the engine font, found next to the engine whatever the working
// directory (#648), on first use (#451). A failure is not cached: a later call tries again.
static bool loadEngineFont()
{
    if (!Resources::font) {
        try {
            Resources::font = std::make_shared<mcrf::render::text::Font>(McRFPy_API::engineFontPath().string());
        } catch (const std::runtime_error&) {
            return false;   // the caller reports the path (#648)
        }
    }
    return true;
}
void GameEngine::drawCurrentScene(mcrf::EngineWindow& w, const mcrf::render::Target* target,
                                  const mcrf::render::View& view) {
    mcrf::render::collectReleased();   // #755: textures and shaders released on other threads
    if (!target) requireBackbuffer();
    // The pass clears the target to the window's clear (#732 S2: black, or nothing for a
    // transparent window): a scene draws over nothing (an invisible scene draws nothing at all).
    auto pass = target ? w.context->beginPass(*target, w.clearColor(), view)
                       : w.context->beginBackbufferPass(w.clearColor(), view);
    currentScene(w)->render(*w.context);
}

void GameEngine::requireBackbuffer() const {
    // #451: the headless backbuffer is a GL resource, created by the device on the first draw.
    if (headless) mcrf::require_display("rendering");
}

void GameEngine::createScene(std::string s) { scenes[s] = std::make_shared<PyScene>(this); }

void GameEngine::registerScene(const std::string& name, std::shared_ptr<Scene> scenePtr) {
    scenes[name] = scenePtr;
}

void GameEngine::unregisterScene(const std::string& name) {
    // #732 S5a: what follows is done for every window (one until #732 S5b), in id order, each
    // step for all of them before the next step.
    struct Showing { mcrf::EngineWindow* w; bool was_current; std::string entered; };
    std::vector<Showing> shown;
    shown.reserve(windows.size());
    // #730 (S9): before anything is looked up, since the exits it fires run Python
    for (size_t i = 0; i < windows.size(); ++i) {
        mcrf::EngineWindow& w = *windows[i];
        const bool was_current = w.scene == name && scenes.count(name);
        if (was_current) leaveSceneInput(w);
        shown.push_back({&w, was_current, {}});
    }
    auto it = scenes.find(name);
    if (it != scenes.end()) {
        for (Showing& sh : shown) {
            mcrf::EngineWindow& w = *sh.w;
            SceneTransition& transition = w.transition;
            // A transition to or from this scene cannot complete: its end would make an
            // unregistered name the current scene (a null Scene at the next event or draw).
            // If the OUTGOING scene is the one going, the transition's target is where the
            // engine was headed: it becomes current (and gets on_enter, below).
            std::string& entered = sh.entered;
            if (transition.type != TransitionType::None &&
                (transition.toScene == name || transition.fromScene == name)) {
                if (transition.fromScene == name && transition.toScene != name &&
                    scenes.find(transition.toScene) != scenes.end()) {
                    entered = transition.toScene;
                }
                transition.type = TransitionType::None;
            }
            // If this was the active scene, we need to handle that
            if (w.scene == name) {
                w.scene.clear();
                if (!entered.empty()) {
                    w.scene = entered;
                } else {
                    // No transition target: the first other scene in name order, or none.
                    for (const auto& [sceneName, scenePtr] : scenes) {
                        if (sceneName != name) {
                            w.scene = sceneName;
                            break;
                        }
                    }
                }
            }
        }
        scenes.erase(it);
        for (Showing& sh : shown) {
            if (McRFPy_API::exitPending()) break;   // #557: no more callbacks after an exit request
            mcrf::EngineWindow& w = *sh.w;
            if (!sh.entered.empty() && w.scene == sh.entered) {
                McRFPy_API::triggerSceneChange("", sh.entered);
                if (McRFPy_API::exitPending()) break;
            }
            if (sh.was_current && w.scene != name && scenes.count(w.scene)) enterSceneInput(w);   // #730: its remembered focus
        }
    }
}

void GameEngine::setWindowScale(float multiplier)
{
    // main window: mcrfpy.setScale()
    mcrf::EngineWindow& w = mainWindow();   // mcrfpy.setScale(): the main window's
    if (!headless && w.platform) {
        w.platform->setSize(mcrf::Vector2u(w.game_resolution.x * multiplier, w.game_resolution.y * multiplier));
        w.updateViewport();
    }
}

// Emscripten callback support
#ifdef __EMSCRIPTEN__
#include <emscripten.h>

// Static callback for emscripten_set_main_loop_arg
static void emscriptenMainLoopCallback(void* arg) {
    GameEngine* engine = static_cast<GameEngine*>(arg);
    if (!engine->isRunning()) {
        emscripten_cancel_main_loop();
        engine->cleanup();
        return;
    }
    engine->doFrame();
    if (McRFPy_API::exitPending()) GameEngine::exitForPendingSystemExit();
}
#endif

void GameEngine::exitForPendingSystemExit()
{
    const bool is_exit = McRFPy_API::pendingIsSystemExit();
    McRFPy_API::raisePendingExit();
    // PyErr_Print() on SystemExit runs atexit (the #468 release included), finalizes and
    // exits the process. In inspect mode (-i) CPython instead prints it and carries on --
    // that is what a top-level sys.exit() does there, and so does a callback's: we return
    // and the loop continues. Never _Exit() here: this is a user-reachable path.
    // #569: any other exception is an uncaught one: printed once, here, and the loop
    // stops with exit status 1 (run() ends in _Exit(exit_code)); under -i it carries on.
    PyErr_Print();
    if (!is_exit && McRFPy_API::game && !McRFPy_API::game->getConfig().interactive_mode) {
        McRFPy_API::signalPythonException();
        McRFPy_API::game->quit();
    }
}

void GameEngine::run()
{
    //std::cout << "GameEngine::run() starting main loop..." << std::endl;

    // #411 - The engine's own loop drives the clock from here on. If a background thread
    // already claimed it with step()/advance() (headless --run-forever), the two would run
    // frame bodies concurrently over one scene graph. Refuse, loudly, rather than race.
    if (!claimClock()) {
        if (PyErr_Occurred()) PyErr_Print();
        std::cerr << "mcrogueface: the main loop cannot start: a background thread is already "
                     "driving the simulation clock with mcrfpy.step()/advance().\n"
                     "  Only one thread may run frames. Either let the main loop run them, or "
                     "drive the clock from one thread and do not pass --run-forever.\n";
        running = false;
        McRFPy_API::signalPythonException();
        return;
    }

    frameTime = 0.016f; // Initialize to ~60 FPS
    clock.restart();
    live_clock = !headless;   // #839
    frame_dt_pending = true;

#ifdef __EMSCRIPTEN__
    // Browser: use callback-based loop (non-blocking)
    // Start with 0 (requestAnimationFrame), then set timing based on framerate_limit
    emscripten_set_main_loop_arg(emscriptenMainLoopCallback, this, 0, 1);

    // Apply framerate_limit setting (0 = use RAF, >0 = use setTimeout)
    // main window: the loop's pacing (plan Q9)
    if (mainWindow().framerate_limit == 0) {
        emscripten_set_main_loop_timing(EM_TIMING_RAF, 1);
    } else {
        int interval_ms = 1000 / mainWindow().framerate_limit;
        emscripten_set_main_loop_timing(EM_TIMING_SETTIMEOUT, interval_ms);
    }
#else
    // Desktop: traditional blocking loop
    // #581: a game.py that raised at top level has already failed the run; no frames.
    if (McRFPy_API::shouldExit()) running = false;
    while (running)
    {
        doFrame();
        // #557: a callback raised SystemExit. The frame has unwound; exit from here, the
        // top of the loop, with the code and teardown of a top-level sys.exit()
        // (PyErr_Print -> Py_Exit: atexit, then finalization).
        if (McRFPy_API::exitPending()) exitForPendingSystemExit();
    }

    // Clean up before exiting the run loop
    cleanup();

    // #144: Quick exit to avoid cleanup segfaults in Python/C++ destructor ordering
    // This is a pragmatic workaround - proper cleanup would require careful
    // attention to shared_ptr cycles and Python GC interaction
    // #569: _Exit skips stdio flushing and atexit, so flush what is buffered first, and
    // exit with the status an uncaught callback exception set (it used to be always 0).
    if (Py_IsInitialized()) {
        PyGILState_STATE gstate = PyGILState_Ensure();
        for (const char* name : {"stdout", "stderr"}) {
            PyObject* stream = PySys_GetObject(name);  // borrowed
            if (stream && stream != Py_None) {
                mcrf::PyRef r(PyObject_CallMethod(stream, "flush", NULL));
                if (!r) PyErr_WriteUnraisable(stream);  // reported, not hidden; we exit regardless
            }
        }
        PyGILState_Release(gstate);
    }
    std::fflush(nullptr);
    std::_Exit(McRFPy_API::shouldExit() ? McRFPy_API::exit_code.load() : 0);
#endif
}

void GameEngine::doFrame()
{
    // Callbacks run in here; a screenshot they take draws the state as it is then (#568).
    struct FrameScope {  // restores what it found (always false now: a frame cannot be re-entered, #551)
        bool& flag;
        bool saved;
        explicit FrameScope(bool& f) : flag(f), saved(f) { flag = true; }
        ~FrameScope() { flag = saved; }
    } frameScope(in_frame);
    // #824: one simulation clock. A live (windowed) frame advances it by the frame's dt,
    // the same dt Scene.update(), the animations and the transitions get, as runSimFrame()
    // does for step()/advance(); so in play simulation_time is the live clock. Headless,
    // only step()/advance() move it (a headless --run-forever loop leaves it frozen: #448).
    if (!headless) advanceSimulationClock(frameTime);
    frame_dt_pending = false;
    // #341: simulation metrics belong to this frame's sim pass; render counters are
    // cleared/published around the render pass below.
    metrics.beginSimFrame();

    // #564: a terminal key press held back for its text (none came) goes out now; this
    // covers events injected between frames.
    TerminalLayer::flushPendingKeys();
    if (McRFPy_API::exitPending()) return;

    // #557: a callback that raises SystemExit stops the frame's dispatch; the frame
    // returns, and the loop exits at the top (see run()).
    // #732 S5a: each window's scene, in id order (by index: a callback may open a window).
    for (size_t i = 0; i < windows.size(); ++i) {
        currentScene(*windows[i])->update();
        refreshOverlayHover(*windows[i]);   // #730: overlay content changed under a still pointer
        if (McRFPy_API::exitPending()) return;
    }
    testTimers(simulation_time);   // #824: the simulation clock, windowed and headless
    if (McRFPy_API::exitPending()) return;
    // #550: blink phases of terminal layers, on the timers' clock (no-op unless one blinks)
    TerminalLayer::tickAll(simulation_time);
    // #730: the native widgets' presentation timing (tooltip delay), on the same clock
    mcrf::WidgetClock::tickAll(simulation_time);

    // Update Python scenes
    {
        ScopedTimer pyTimer(metrics.pythonScriptTime);
        // #732 S5a: every window's scene, in id order
        for (size_t i = 0; i < windows.size() && !McRFPy_API::exitPending(); ++i)
            McRFPy_API::updatePythonScene(windows[i]->scene, frameTime);
    }
    if (McRFPy_API::exitPending()) return;
    mcrf::audio::sweep();  // #440: release sounds that finished playing

    // Update animations with the whole frame time. A long frame (a stall, a load in a
    // callback) is time that passed: dropping it used to leave every running animation
    // permanently behind the clock (#397). An animation clamps at its end value.
    if (frameTime > 0.0f) {
        ScopedTimer animTimer(metrics.animationTime);
        AnimationManager::getInstance().update(frameTime);
    }
    if (frameTime > 0.0f) UIParticleEmitter::tickAll(frameTime);  // #107: particles, on the same clock
    if (McRFPy_API::exitPending()) return;
    // #634: 3D entity walks and skeletal animation, on the same clock as the animations
    mcrf::Viewport3D::updateAll(frameTime);
    if (McRFPy_API::exitPending()) return;

    if (!headless) {
        sUserInput();
        if (McRFPy_API::exitPending()) return;
        PyTray::dispatchClicks();   // #732 S4a: clicks SDL queued during the event pump
        if (McRFPy_API::exitPending()) return;
        TerminalLayer::flushPendingKeys();   // #564: the end of this frame's input
        if (McRFPy_API::exitPending()) return;
    }
    if (!paused)
    {
    }

    // #529: a screenshot taken while this frame is being drawn would read half a frame.
    RenderScope renderScope(render_in_progress);

    // #732 S5a: every window draws its frame, in id order (plan section 4).
    // A transition that ends runs on_exit/on_enter: after a callback asked to exit, no other
    // window advances (#557).
    for (size_t i = 0; i < windows.size(); ++i) {
        renderWindow(*windows[i]);
        if (McRFPy_API::exitPending()) break;
    }

    // Record work time before display (which may block for vsync/framerate limit)
    metrics.workTime = clock.elapsedSeconds() * 1000.0f;

    // Display the frame
    // #219 - Release GIL during display() to allow background threads to run
    // (#584: --screenshot never reaches the frame loop: saveStartupScreenshot())
    // #732 S5a: every window presents, then the frame limit is slept out once, for the loop.
    // The main window paces: it swaps with the swap interval its vsync asks for (what the
    // driver granted, platform::Window::vsync()); any other window would swap with 0, so N
    // windows do not wait for N vblanks.
    Py_BEGIN_ALLOW_THREADS
    for (size_t i = 0; i < windows.size(); ++i) {
        mcrf::EngineWindow& w = *windows[i];
        // main window: the loop paces on it (plan Q9)
        const bool paces = &w == &mainWindow();
        const int interval = paces && w.platform && w.platform->vsync() ? 1 : 0;
        render_device->present(w.surface, interval);
    }
    paceFrame();
    Py_END_ALLOW_THREADS
    renderScope.end();

    // #219 - Safe window for background threads to modify UI
    // This runs AFTER display() but BEFORE the next frame's processing
    parkForLockHolders();

    currentFrame++;
    frameTime = clock.restart();
    frame_dt_pending = true;
    float fps = 1 / frameTime;

    // Update profiling metrics
    metrics.updateFrameTime(frameTime * 1000.0f); // Convert to milliseconds

    // Record frame data for benchmark logging (if running)
    g_benchmarkLogger.recordFrame(metrics);

    int whole_fps = metrics.fps;
    int tenth_fps = (metrics.fps * 10) % 10;
    (void)whole_fps; (void)tenth_fps; (void)fps; // Suppress unused variable warnings

    // In windowed mode, check if window was closed
    // main window: closing it ends the run (#732 S5b: any window's close)
    if (!headless && mainWindow().platform && !mainWindow().platform->isOpen()) {
        running = false;
    }

    // In headless exec mode, auto-exit when no timers remain
    if (config.auto_exit_after_exec && timers.empty()) {
        running = false;
    }

    // Check if a Python exception has signaled exit
    if (McRFPy_API::shouldExit()) {
        running = false;
    }
}

// #824: a live frame's advance of the simulation clock. The clock is whole milliseconds;
// the sub-millisecond rest of each dt is carried to the next frame, so the clock is always
// the summed frame dt truncated to whole ms and never drifts from it.
void GameEngine::advanceSimulationClock(float dt)
{
    if (!(dt > 0.0f)) return;   // a zero (or non-finite) dt is no time
    simulation_carry_ms += static_cast<double>(dt) * 1000.0;
    const double whole = std::floor(simulation_carry_ms);
    simulation_carry_ms -= whole;
    simulation_time += static_cast<int>(whole);
}

int GameEngine::liveSimulationTime() const
{
    if (!live_clock) return simulation_time;
    double ms = simulation_carry_ms + static_cast<double>(clock.elapsedMicroseconds()) / 1000.0;
    if (frame_dt_pending) ms += static_cast<double>(frameTime) * 1000.0;
    return simulation_time + static_cast<int>(std::floor(ms));
}

bool GameEngine::advanceTransition(mcrf::EngineWindow& w, float dt)
{
    SceneTransition& transition = w.transition;
    transition.update(dt);
    if (!transition.isComplete()) return false;
    // Transition complete - finalize scene change
    // #730 (S9): the old scene's hover and capture end while it is current. Their
    // callbacks run Python, so the transition's names are taken first.
    const std::string from = transition.fromScene, to = transition.toScene;
    if (to != w.scene) leaveSceneInput(w);
    w.scene = to;
    transition.type = TransitionType::None;
    McRFPy_API::triggerSceneChange(from, to);
    if (to != from) enterSceneInput(w);   // #730: its remembered focus
    return true;
}

void GameEngine::renderWindow(mcrf::EngineWindow& w)
{
    // get_metrics() is the main window's render (#341: published by endRender()).
    // main window: get_metrics() and the profiler
    const bool main = &w == &mainWindow();
    if (main) metrics.beginRender();

    // Handle scene transitions
    if (w.transition.type != TransitionType::None)
    {
        // A transition that completes this frame draws nothing more this frame.
        if (!advanceTransition(w, frameTime))
        {
            // Render transition
            requireBackbuffer();
            auto pass = w.context->beginBackbufferPass(w.clearColor(), w.gameView());
            w.transition.render(*w.context);
        }
    }
    else
    {
        // Normal scene rendering
        drawCurrentScene(w, nullptr, w.gameView());
    }

    if (main) metrics.endRender();  // #341: publish this frame's counters for get_metrics()

    // Update and render profiler overlay (if enabled): the main window's
    if (main && profilerOverlay && !headless) {
        profilerOverlay->update(metrics, profiler_key == mcrf::Key::Unknown ? nullptr
                                                       : PyKey::name_of(profiler_key));
        auto pass = w.context->beginBackbufferPass(std::nullopt, w.gameView());
        profilerOverlay->render(*w.context);
    }

    // #730: the engine overlay, in window pixels: after the scene, its transition and the
    // profiler: the developer tools are drawn here too. A second pass on the backbuffer
    // (#755 S5), never in renderScene(), so no screenshot shows it; after endRender(), so
    // get_metrics() does not count it. Nothing at all while it is empty.
    if (!w.overlay.empty()) {
        auto pass = w.context->beginBackbufferPass(std::nullopt,
                                                   w.overlay.view(render_device->backbufferSize(w.surface)));
        w.overlay.draw(*w.context);
    }
}

void GameEngine::paceFrame()
{
#ifndef __EMSCRIPTEN__
    // The browser runs the frames (run()'s emscripten_set_main_loop_timing is the limit).
    // Headless there is no window and nothing paces, as before.
    // main window: the loop's pacing (plan Q9)
    if (mcrf::platform::Window* pw = mainWindow().platform.get()) pw->waitForFrameLimit();
#endif
}

std::shared_ptr<Timer> GameEngine::getTimer(const std::string& name)
{
    auto it = timers.find(name);
    if (it != timers.end()) {
        return it->second;
    }
    return nullptr;
}

// Note: manageTimer() removed in #173 - use Timer objects directly

// #411 - The clock owner. File-static rather than an engine member because the release
// runs from a thread_local destructor at thread exit, which can outlive the engine.
namespace {
std::atomic<std::thread::id> clock_owner{};
// #556: whether the owner thread is a daemon thread (set with the claim, read at shutdown).
// A daemon never "ends" before the interpreter is torn down, so a close deferred until it
// ends would never come.
std::atomic<bool> clock_owner_daemon{false};

// threading.current_thread().daemon for the calling thread; false with a Python error set on
// failure. Needs the GIL (the callers are Python bindings).
bool current_thread_is_daemon(bool& out)
{
    PyGILState_STATE g = PyGILState_Ensure();
    bool ok = false;
    PyObject* threading = PyImport_ImportModule("threading");
    PyObject* thread = threading ? PyObject_CallMethod(threading, "current_thread", nullptr) : nullptr;
    PyObject* daemon = thread ? PyObject_GetAttrString(thread, "daemon") : nullptr;
    if (daemon) {
        int v = PyObject_IsTrue(daemon);
        if (v >= 0) { out = (v != 0); ok = true; }
    }
    Py_XDECREF(daemon);
    Py_XDECREF(thread);
    Py_XDECREF(threading);
    PyGILState_Release(g);
    return ok;
}

struct ClockOwnerRelease {
    bool owns = false;
    ~ClockOwnerRelease() {
        if (!owns) return;
        std::thread::id me = std::this_thread::get_id();
        clock_owner.compare_exchange_strong(me, std::thread::id{});
        // The owner is gone: if shutdown was waiting on it, nothing can open a window now.
        std::lock_guard<std::mutex> g(deferred_close_mtx);
        if (deferred_close) {
            deferred_close->shutdown();
            deferred_close = nullptr;
        }
    }
};
thread_local ClockOwnerRelease clock_owner_release;
}

// #556 - Called on the exiting main thread before it joins the other threads. The frame
// lock may stop granting only when no thread can open a window any more: when the main
// thread owns the clock or nobody does. If another live thread drives the clock (#411) it
// keeps running frames while the main thread joins it, and its waiters must still be
// served; the lock then closes when that thread ends (its ownership has no other release
// point), which is when the join can finish.
void GameEngine::closeFrameLockForShutdown()
{
    std::lock_guard<std::mutex> g(deferred_close_mtx);
    const std::thread::id owner = clock_owner.load();
    if (owner == std::thread::id{} || owner == std::this_thread::get_id() ||
        clock_owner_daemon.load()) {
        // Nobody can open a window, or the owner is a daemon thread that will not end by
        // itself before the interpreter is torn down: waiting for it would wait forever.
        frameLock.shutdown();
    } else {
        deferred_close = &frameLock;
    }
}

bool GameEngine::claimClock()
{
    const std::thread::id me = std::this_thread::get_id();
    std::thread::id expected{};
    if (clock_owner.compare_exchange_strong(expected, me)) {
        // The main thread is never a daemon (and the constructor claims before Python is up).
        bool daemon = false;
        if (me != main_thread_id && !current_thread_is_daemon(daemon)) {
            clock_owner.store(std::thread::id{});   // the claim did not take; the error is set
            return false;
        }
        clock_owner_daemon.store(daemon);
        clock_owner_release.owns = true;
        return true;
    }
    return expected == me;
}

bool GameEngine::ownsClock() const
{
    const std::thread::id owner = clock_owner.load();
    if (owner == std::thread::id{}) return isMainThread();
    return owner == std::this_thread::get_id();
}

void GameEngine::testTimers(int now)
{
    auto it = timers.begin();
    while (it != timers.end())
    {
        if (McRFPy_API::exitPending()) return;  // #557: a callback asked to exit; no more run
        // Keep a local copy of the timer to prevent use-after-free.
        // If the callback calls stop(), the timer may be marked for removal,
        // but we need the Timer object to survive until test() returns.
        auto timer = it->second;

        // Skip stopped timers (they'll be removed below)
        if (!timer->isStopped()) {
            timer->test(now);
        }

        // Remove timers that have been stopped (including one-shot timers that fired), and
        // any whose callback was cleared. Before #397 the headless pass checked only the
        // callback and this one only `stopped`, so a fired one-shot stayed in the headless map.
        // Note: Check it->second (current map value) in case callback replaced it.
        if (it->second->isStopped() || it->second->getCallback() == Py_None)
        {
            it = timers.erase(it);
        }
        else
        {
            it++;
        }
    }
}

// #497 - mcrfpy.keyboard reports what the event stream says, not the hardware. A key event
// carries the modifiers in effect for it (the backend reports them, automation computes
// them), and that value stands until the next key event. A window
// that loses focus stops receiving key releases, so it also forgets what was held, after
// routeEvent has delivered their releases (#815, releaseHeldKeys).
//
// #549: this is also where held keys are tracked. A KeyPressed for a key already held is an
// auto-repeat. Forgetting the held set on focus loss matters: a key released while the
// window was unfocused never delivers its release, and without the reset the next real
// press of that key would be reported as a repeat forever.
void GameEngine::noteKeyModifiers(mcrf::WindowInput& in, const mcrf::platform::RawEvent& event)
{
    in.key_event_repeat = false;
    if (event.type == RawType::KeyPressed || event.type == RawType::KeyReleased) {
        const int code = static_cast<int>(event.key);
        if (code >= 0 && code < static_cast<int>(mcrf::Key::KeyCount)) {
            if (event.type == RawType::KeyPressed) {
                in.key_event_repeat = in.keys_held[code];
                in.keys_held[code] = true;
            } else {
                in.keys_held[code] = false;
            }
        }
        in.mods = event.mods;
        // #511: X11 reports the modifier state from BEFORE the event (the SFML backend passed
        // it on, so a modifier key's own event carried its bit inverted: press -> False,
        // release -> True); automation and SDL report the state after it. For a modifier key's
        // own event that one modifier comes from the held keys instead, on every backend: its
        // press counts, its release does not, and the other side (LShift/RShift) still does.
        using K = mcrf::Key;
        auto held = [&in](K a, K b) { return in.keys_held[a] || in.keys_held[b]; };
        switch (event.key) {
            case K::LShift:   case K::RShift:   in.mods.shift  = held(K::LShift, K::RShift); break;
            case K::LControl: case K::RControl: in.mods.ctrl   = held(K::LControl, K::RControl); break;
            case K::LAlt:     case K::RAlt:     in.mods.alt    = held(K::LAlt, K::RAlt); break;
            case K::LSystem:  case K::RSystem:  in.mods.system = held(K::LSystem, K::RSystem); break;
            default: break;
        }
    } else if (event.type == RawType::FocusLost) {
        in.mods = mcrf::Modifiers{};
        in.keys_held.reset();
        in.game_keys_held.reset();
        in.overlay_keys.reset();   // #730
        in.unknown_key_owner = mcrf::WindowInput::KeyOwner::None;
        in.buttons_down = 0;   // the releases may never arrive (#590 ends the capture the same way)
    }
}

// #591: one dispatch point for every backend (each translates its focus window events into
// RawEvent's FocusLost/FocusGained) and for automation's injected events. The state is recorded even
// when an exit is pending; only the callback is skipped then (#557).
void GameEngine::noteFocus(mcrf::EngineWindow& w, bool gained)
{
    if (w.input.unfocus_pending) {
        // #821: the loss began earlier (beginFocusLoss). Its FocusLost owes on_unfocus. A gain
        // before it (a release's callback called automation.gainFocus()) cancels the loss: the
        // callbacks never saw it as a change, so neither callback runs.
        w.input.unfocus_pending = false;
        w.input.focused = gained;
        if (gained || McRFPy_API::exitPending()) return;
        PyWindow::call_focus_callback(w, false);
        return;
    }
    if (gained == w.input.focused) return;
    w.input.focused = gained;
    if (McRFPy_API::exitPending()) return;
    PyWindow::call_focus_callback(w, gained);
}

void GameEngine::beginFocusLoss(mcrf::EngineWindow& w)
{
    if (!w.input.focused) return;   // already unfocused: a repeated FocusLost changes nothing
    w.input.focused = false;
    w.input.unfocus_pending = true;
}

bool GameEngine::devToolsOwnKeyboard() const
{
    // main window: the developer tools are the main window's (plan Q8)
    return mainWindow().devtools.ownsFocus();
}

bool GameEngine::devToolsOwnKeyboard(mcrf::WindowId id) const
{
    return window(id).devtools.ownsFocus();
}

mcrf::DevTools& GameEngine::devTools(mcrf::WindowId id)
{
    return window(id).devtools;
}

void GameEngine::setDevToolsEnabled(bool on)
{
    dev_tools_enabled = on;
    if (!on) for (auto& w : windows) w->devtools.hideAll();   // every window's tools
}

bool GameEngine::isKeyHeld(int code) const
{
    // main window: mcrfpy.keyboard
    if (code < 0 || code >= static_cast<int>(mainWindow().input.game_keys_held.size())) return false;
    if (devToolsOwnKeyboard()) return false;  // its keys are the tool's, not the game's
    return mainWindow().input.game_keys_held[code];
}

void GameEngine::noteGameKey(mcrf::WindowInput& in, const mcrf::platform::RawEvent& event, bool reached_game)
{
    // A developer tool taking the keyboard ends every hold the game knew of: the releases now
    // go to the tool, so a key held across the opening would otherwise stay held forever.
    const bool tools_have_keyboard = devToolsOwnKeyboard(in.id);
    if (tools_have_keyboard && !in.devtools_had_keyboard) in.game_keys_held.reset();
    in.devtools_had_keyboard = tools_have_keyboard;

    if (event.type != RawType::KeyPressed && event.type != RawType::KeyReleased) return;
    const int code = static_cast<int>(event.key);
    if (code < 0 || code >= static_cast<int>(mcrf::Key::KeyCount)) return;
    if (event.type == RawType::KeyReleased) in.game_keys_held[code] = false;  // swallowed or not
    else if (reached_game) in.game_keys_held[code] = true;
}

// #495 - Deliver one typed code point to the current scene's on_text. A window system may
// report control characters (Backspace 8, Tab 9, Enter 13, Escape 27, Delete 127) as text
// (SFML on X11 did; SDL's text input never does). Those are keys, and on_key already carries
// them, so on_text gets printable code points only. A value that is not a
// Unicode scalar can't be UTF-8 and is a backend bug, not something to repair.
void GameEngine::dispatchText(mcrf::WindowInput& in, const mcrf::InputEvent& ev)
{
    const uint32_t cp = ev.codepoint;
    if (cp < 0x20 || (cp >= 0x7F && cp <= 0x9F)) return;
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        std::cerr << "TextEntered: dropped invalid code point U+" << std::hex << cp << std::dec << std::endl;
        return;
    }
    std::string utf8;
    if (cp < 0x80) { utf8 += static_cast<char>(cp); }
    else if (cp < 0x800) {
        utf8 += static_cast<char>(0xC0 | (cp >> 6));
        utf8 += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        utf8 += static_cast<char>(0xE0 | (cp >> 12));
        utf8 += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        utf8 += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        utf8 += static_cast<char>(0xF0 | (cp >> 18));
        utf8 += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        utf8 += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        utf8 += static_cast<char>(0x80 | (cp & 0x3F));
    }

    // #730 (D2): a keystroke's text goes only where its key could still have gone. The text of
    // a key the engine overlay consumed is the overlay's alone, whatever its handlers return;
    // the text of a key scene.on_key consumed never reaches the overlay (nor, below, the focus
    // chain); any other text goes to the overlay's focus chain first.
    mcrf::EngineWindow& w = window(in.id);   // #732 S5a: the window the text was typed in
    const bool scene_took = ev.keystroke != 0 && in.scene_took_keystroke == ev.keystroke;
    if (ev.keystroke != 0 && in.overlay_took_keystroke == ev.keystroke) {
        w.overlay.routeFocusChain(in, ev);
        return;
    }
    if (!scene_took &&
        (w.overlay.routeFocusChain(in, ev) != mcrf::InputResult::Pass || McRFPy_API::exitPending())) return;

    std::shared_ptr<Scene> current = getSceneShared(w.scene);   // kept alive across the callbacks
    if (!current) return;
    // #730 (plan 5): scene.on_text first (property, else the subclass method); truthy consumes.
    const mcrf::InputResult r = current->text_callable && !current->text_callable->isNone()
        ? current->text_callable->call(utf8)
        : McRFPy_API::triggerTextEvent(w.scene, utf8);
    if (r != mcrf::InputResult::Pass || McRFPy_API::exitPending() || currentScene(w) != current.get()) return;
    // The text of a key scene.on_key consumed is the scene's: a hotkey types nothing.
    if (scene_took) return;
    if (auto* pyscene = dynamic_cast<PyScene*>(current.get())) pyscene->routeFocusChain(ev);
}

bool GameEngine::routeOverlayKey(mcrf::WindowInput& in, const mcrf::InputEvent& ev)
{
    mcrf::EngineOverlay& overlay = window(in.id).overlay;   // #732 S5a: the key's window's
    const int code = static_cast<int>(ev.key);
    const bool tracked = code >= 0 && code < static_cast<int>(mcrf::Key::KeyCount);
    if (devToolsOwnKeyboard(in.id)) {
        // #730 (D3): a focused developer tool consumes every key event, the REPEATED of a key
        // the game took the PRESSED of included (#613: nothing is held for the game meanwhile).
        // Half a key is never anyone's: such a key stays the game's (a repeat does not make it
        // the overlay's), so its RELEASED goes to the game; only a key whose PRESSED the overlay
        // took has its release swallowed.
        using Owner = mcrf::WindowInput::KeyOwner;
        const bool release = ev.state == mcrf::KeyState::Released;
        if (tracked) {
            if (release && !in.overlay_keys[code]) return false;
            if (release) in.overlay_keys[code] = false;
            else if (ev.state == mcrf::KeyState::Pressed) in.overlay_keys[code] = true;
            in.game_keys_held[code] = false;
        } else if (in.unknown_key_owner == Owner::Game) {
            // (an Unknown key has no repeat detection: until its RELEASED it is the game's)
            if (release) {
                in.unknown_key_owner = Owner::None;
                return false;
            }
        } else {
            in.unknown_key_owner = release ? Owner::None : Owner::Overlay;
        }
        if (!release) in.overlay_took_keystroke = ev.keystroke;
        overlay.routeFocusChain(in, ev);
        return true;
    }
    if (!tracked) {
        // An Unknown key: every event of it arrives as PRESSED or RELEASED (no repeat detection),
        // so all of them belong to the owner the first PRESSED found, until a RELEASED.
        using Owner = mcrf::WindowInput::KeyOwner;
        const bool release = ev.state == mcrf::KeyState::Released;
        if (in.unknown_key_owner == Owner::Overlay) {
            if (release) in.unknown_key_owner = Owner::None;
            else in.overlay_took_keystroke = ev.keystroke;
            overlay.routeFocusChain(in, ev);
            return true;
        }
        if (in.unknown_key_owner == Owner::Game) {
            if (release) in.unknown_key_owner = Owner::None;
            return false;
        }
        if (release) return false;   // a release whose press nobody saw: the game's, as before
        if (overlay.routeFocusChain(in, ev) == mcrf::InputResult::Pass) {
            in.unknown_key_owner = Owner::Game;
            return McRFPy_API::exitPending();
        }
        in.unknown_key_owner = Owner::Overlay;
        in.overlay_took_keystroke = ev.keystroke;
        return true;
    }
    if (ev.state != mcrf::KeyState::Pressed) {
        // Half a key is never anyone's: a key keeps the owner its PRESSED found.
        if (!tracked || !in.overlay_keys[code]) return false;
        if (ev.state == mcrf::KeyState::Released) in.overlay_keys[code] = false;
        else in.overlay_took_keystroke = ev.keystroke;   // the text a repeat types is the overlay's
        overlay.routeFocusChain(in, ev);
        return true;
    }
    in.overlay_keys[code] = false;   // a fresh press: a lost release ended the old one
    const mcrf::InputResult r = overlay.routeFocusChain(in, ev);
    if (r == mcrf::InputResult::Pass) return McRFPy_API::exitPending();
    in.overlay_took_keystroke = ev.keystroke;
    in.overlay_keys[code] = true;
    in.game_keys_held[code] = false;   // #613: never held for the game (noteGameKey set it)
    return true;
}

void GameEngine::routeKey(mcrf::WindowInput& in, const mcrf::InputEvent& ev)
{
    mcrf::EngineWindow& w = window(in.id);   // #732 S5a: the window the key was pressed in
    std::shared_ptr<Scene> current = getSceneShared(w.scene);   // kept alive across the callbacks
    if (!current) return;
    // #730 (plan 5): 3. scene.on_key, else the Scene subclass method. A truthy return (or a raise)
    // consumes the key. Each event routes on its own: a consumed PRESS does not hide its RELEASE.
    const mcrf::InputResult r = current->key_callable && !current->key_callable->isNone()
        ? current->key_callable->call(ev)
        : McRFPy_API::triggerKeyEvent(w.scene, ev);
    if (r != mcrf::InputResult::Pass && ev.state != mcrf::KeyState::Released)
        in.scene_took_keystroke = ev.keystroke;
    // 4. A key that changed the current scene belonged to the old one.
    if (r != mcrf::InputResult::Pass || McRFPy_API::exitPending() || currentScene(w) != current.get()) return;
    // 5. The focused drawable, then its ancestors.
    if (auto* pyscene = dynamic_cast<PyScene*>(current.get())) pyscene->routeFocusChain(ev);
}

bool GameEngine::releaseHeldKeys(mcrf::WindowInput& in, bool injected)
{
    // A window that loses focus never receives the releases of the keys held at that moment, so
    // the engine delivers them, each as the real release would go (#815). Non-modifier keys go
    // first, with the modifiers as held then; then the modifier keys, each release clearing its
    // own bit (noteKeyModifiers), as a real one does. A release's callback may press another key
    // (automation.keyDown): the game saw that PRESSED, so it gets its RELEASED too, in another
    // round, until nothing is held. A callback that presses a key in every round would never let
    // focus go; after kMaxRounds that is an error (fail early), and what is still held is
    // forgotten without a release, as before #815.
    using Owner = mcrf::WindowInput::KeyOwner;
    constexpr int kMaxRounds = 16;
    auto modifier = [](int c) { return c >= mcrf::Key::LControl && c <= mcrf::Key::RSystem; };
    for (int round = 0; round < kMaxRounds; ++round) {
        std::vector<mcrf::Key> keys;
        for (int c = 0; c < mcrf::Key::KeyCount; ++c)
            if (in.keys_held[c] && !modifier(c)) keys.push_back(static_cast<mcrf::Key>(c));
        if (in.unknown_key_owner != Owner::None) keys.push_back(mcrf::Key::Unknown);
        for (int c = 0; c < mcrf::Key::KeyCount; ++c)
            if (in.keys_held[c] && modifier(c)) keys.push_back(static_cast<mcrf::Key>(c));
        if (keys.empty()) return true;
        for (const mcrf::Key k : keys) {
            const bool tracked = k != mcrf::Key::Unknown;
            // a callback may have released it already (automation.keyUp in an earlier handler)
            if (tracked ? !in.keys_held[k] : in.unknown_key_owner == Owner::None) continue;
            mcrf::platform::RawEvent release;
            release.type = RawType::KeyReleased;
            release.key = k;
            release.mods = in.mods;
            routeEvent(release, injected, in.id);
            if (tracked) in.focus_released[k] = true;
            else in.unknown_focus_released = true;
            if (McRFPy_API::exitPending()) return false;   // #557/#569: no further deliveries
        }
    }
    PyErr_Format(PyExc_RuntimeError,
                 "focus loss: a key was pressed during each of %d rounds of releasing the held "
                 "keys (an on_key that presses a key when one is released?); the keys still held "
                 "are forgotten without a RELEASED", kMaxRounds);
    mcrf::print_callback_error("on_key (focus-loss release)");
    return !McRFPy_API::exitPending();
}

void GameEngine::routeEvent(const mcrf::platform::RawEvent& event, bool injected, mcrf::WindowId window)
{
    mcrf::WindowInput& in = windowInput(window);
    // #821: every release a focus loss causes is delivered with window.focused False: the
    // platform's (from_focus_loss: SDL releases the held keys before it reports the loss), then
    // releaseHeldKeys' and the capture's (processEvent), then on_unfocus.
    if (event.type == RawType::FocusLost ||
        (event.type == RawType::KeyReleased && event.from_focus_loss))
        beginFocusLoss(GameEngine::window(window));
    if (event.type == RawType::FocusLost && !releaseHeldKeys(in, injected)) {
        // #815: a release's callback asked to exit. The held state is forgotten and the focus
        // recorded all the same; no other callback runs (noteFocus skips on_unfocus).
        noteKeyModifiers(in, event);
        noteFocus(GameEngine::window(window), false);
        return;
    }
    if (event.type == RawType::KeyPressed || event.type == RawType::KeyReleased) {
        // #815: the real release of a key already released on focus loss is not a second one.
        const bool tracked = event.key >= 0 && event.key < mcrf::Key::KeyCount;
        const bool stale = tracked ? in.focus_released[event.key] : in.unknown_focus_released;
        if (tracked) in.focus_released[event.key] = false;
        else in.unknown_focus_released = false;
        if (stale && event.type == RawType::KeyReleased) {
            noteKeyModifiers(in, event);   // the modifiers it reports still stand (#497)
            return;
        }
    }
    noteKeyModifiers(in, event);                 // #497/#549: before any filtering
    const bool dev = filterDevInput(in, event);  // #496/#503: dev-tool hotkeys and console focus
    // #613: a key a dev tool took is not held for the game, nor (#730, D2) the repeat of a key
    // the engine overlay owns.
    const bool overlay_key = event.type == RawType::KeyPressed && in.key_event_repeat &&
                             event.key >= 0 && event.key < mcrf::Key::KeyCount &&
                             in.overlay_keys[event.key];
    noteGameKey(in, event, !dev && !overlay_key);
    if (dev) {
        // The RELEASED of a key the engine overlay owns is the overlay's even when a dev tool
        // (its hotkey) also took it: the overlay is never left with half a key.
        // processEvent hands it to routeOverlayKey, which keeps it from the game.
        if (event.type != RawType::KeyReleased) return;
        const bool tracked = event.key >= 0 && event.key < mcrf::Key::KeyCount;
        const bool overlay_release = tracked
            ? in.overlay_keys[event.key]
            : in.unknown_key_owner == mcrf::WindowInput::KeyOwner::Overlay;
        if (!overlay_release) {
            // The game's hold on an Unknown key ends with its release, swallowed or not.
            if (!tracked) in.unknown_key_owner = mcrf::WindowInput::KeyOwner::None;
            return;
        }
    }
    processEvent(in, event, injected);
}

// #731 B6: the windows are indexed by id (window 0 is windows[0]; #732 opens the others).
mcrf::EngineWindow& GameEngine::window(mcrf::WindowId id)
{
    for (auto& w : windows) if (w->id == id) return *w;
    throw std::logic_error("GameEngine::window: no window " + std::to_string(id));
}

const mcrf::EngineWindow& GameEngine::window(mcrf::WindowId id) const
{
    for (const auto& w : windows) if (w->id == id) return *w;
    throw std::logic_error("GameEngine::window: no window " + std::to_string(id));
}

mcrf::EngineWindow* GameEngine::windowShowing(const std::string& scene)
{
    for (auto& w : windows) if (w->scene == scene) return w.get();
    return nullptr;
}

mcrf::EngineWindow* GameEngine::windowShowing(const Scene* scene)
{
    if (!scene) return nullptr;
    for (auto& w : windows) {
        auto it = scenes.find(w->scene);
        if (it != scenes.end() && it->second.get() == scene) return w.get();
    }
    return nullptr;
}

mcrf::EngineWindow* GameEngine::windowWithOverlayContent(const UIDrawable& d)
{
    for (auto& w : windows) if (w->overlay.contains(d)) return w.get();
    return nullptr;
}

mcrf::WindowInput& GameEngine::windowInput(mcrf::WindowId id)
{
    return window(id).input;
}

mcrf::EngineOverlay& GameEngine::overlay(mcrf::WindowId id)
{
    return window(id).overlay;
}

const mcrf::WindowInput& GameEngine::windowInput(mcrf::WindowId id) const
{
    for (const auto& w : windows) if (w->id == id) return w->input;
    throw std::logic_error("GameEngine::windowInput: no window " + std::to_string(id));
}

void GameEngine::processEvent(mcrf::WindowInput& in, const mcrf::platform::RawEvent& event, bool injected)
{
    mcrf::EngineWindow& w = window(in.id);   // #732 S5a: the window the event happened in
    std::string actionType;
    int actionCode = 0;

    // Any window's close ends the run: there is one window until #732 S5b.
    if (event.type == RawType::Closed) { running = false; return; }

    // Handle window resize events
    if (event.type == RawType::Resized) {
        // Update the viewport to handle the new window size
        w.updateViewport();
        
        // Notify Python scenes about the resize
        McRFPy_API::triggerResize(w.scene, mcrf::Vector2u(event.size.x, event.size.y));
    }

    else if (event.type == RawType::KeyPressed && in.key_event_repeat) actionType = "repeat";  // #549
    else if (event.type == RawType::KeyPressed) actionType = "start";
    else if (event.type == RawType::KeyReleased) actionType = "end";

    // #601: the event's own position, in game coordinates, is where the pointer is: click
    // handlers hit-test there (never at the hardware cursor, which an injected event does
    // not move), and hover is hit-tested there. Automation sends game coordinates already.
    // #730: the window-pixel position too (the engine overlay's space): a real event's own,
    // an injected one's mapped back from game coordinates.
    auto notePointer = [&](int x, int y) {
        const mcrf::Vector2f p(static_cast<float>(x), static_cast<float>(y));
        in.pointer = injected ? p : w.windowToGameCoords(p);
        in.pointer_px = injected ? w.gameToWindowCoords(p) : p;
        in.pointer_in_window = true;
    };
    // #590: a press of a button the capture already holds proves its release was lost (made where
    // the window never saw it). The holder gets that release first, where the pointer was last
    // known, so every press it took is paired with a release; then this press goes as any does.
    if (event.type == RawType::MouseButtonPressed && event.button < mcrf::MouseButton::ButtonCount &&
        (in.capture.buttons & (1u << event.button))) {
        if (!releaseCapturedButtons(in, 1u << event.button)) return;
    }
    if (event.type == RawType::MouseButtonPressed || event.type == RawType::MouseButtonReleased) {
        notePointer(event.pos.x, event.pos.y);
        if (event.button < mcrf::MouseButton::ButtonCount) {
            const unsigned bit = 1u << event.button;
            if (event.type == RawType::MouseButtonPressed) in.buttons_down |= bit;
            else in.buttons_down &= ~bit;
        }
    }
    else if (event.type == RawType::MouseWheelScrolled)
        notePointer(event.pos.x, event.pos.y);
    else if (event.type == RawType::MouseMoved)
        notePointer(event.pos.x, event.pos.y);

    // #730: the InputEvent this raw event becomes. Window events (resize, focus, the pointer
    // leaving the window) have no kind and dispatch without one.
    mcrf::InputEvent ev;
    bool has_kind = true;
    switch (event.type) {
        case RawType::MouseButtonPressed:
        case RawType::MouseButtonReleased:
            ev.kind = mcrf::InputKind::MouseButton;
            ev.button = event.button;
            ev.state = event.type == RawType::MouseButtonPressed ? mcrf::KeyState::Pressed
                                                                   : mcrf::KeyState::Released;
            break;
        case RawType::MouseMoved:
            ev.kind = mcrf::InputKind::MouseMove;
            break;
        case RawType::MouseWheelScrolled:
            ev.kind = mcrf::InputKind::Scroll;
            // +y = wheel up, +x = right, as RawEvent reports it (#548)
            if (event.horizontal)
                ev.scroll = mcrf::Vector2f(event.delta, 0.f);
            else
                ev.scroll = mcrf::Vector2f(0.f, event.delta);
            break;
        case RawType::KeyPressed:
        case RawType::KeyReleased:
            ev.kind = mcrf::InputKind::Key;
            ev.key = event.key;
            ev.state = event.type == RawType::KeyReleased ? mcrf::KeyState::Released
                       : in.key_event_repeat ? mcrf::KeyState::Repeated : mcrf::KeyState::Pressed;
            ev.keystroke = ++in.keystroke;   // #564: each key event starts a keystroke
            break;
        case RawType::TextEntered:
            ev.kind = mcrf::InputKind::Text;
            ev.codepoint = event.codepoint;
            ev.keystroke = in.keystroke;     // #564: the text a key typed shares its serial
            break;
        default:
            has_kind = false;
            break;
    }
    if (has_kind) {
        ev.window = in.id;
        ev.serial = ++in.event_serial;
        ev.mods = in.mods;
        ev.injected = injected;
        ev.pos = in.pointer;
        ev.pixel = in.pointer_px;
        ev.local = in.pointer;   // the root's space until a router delivers it (#730 step 4)
        ev.buttons_down = in.buttons_down;
    }
    std::optional<EventScope> scope;
    if (has_kind) scope.emplace(*this, ev);

    // #730: buttons go to the router as the InputEvent; the wheel (#548: both wheels) is its
    // own event, on its own hit path.
    if (event.type == RawType::MouseButtonPressed || event.type == RawType::MouseButtonReleased)
    {
        routeButton(in, ev);   // #730: [overlay, scene]
        return;
    }
    else if (event.type == RawType::MouseWheelScrolled)
    {
        routeScroll(in, ev);   // #730: [overlay, scene]
        return;
    }
    else if (event.type == RawType::KeyPressed || event.type == RawType::KeyReleased)
    {
        if (routeOverlayKey(in, ev)) return;   // #730 (D2): the engine overlay first
        actionCode = ActionCode::keycode(event.key);
        if (currentScene(w)->hasAction(actionCode))
        {
            std::string name = currentScene(w)->action(actionCode);
            currentScene(w)->doAction(name, actionType);
            return;
        }
        routeKey(in, ev);   // #730: scene first, then the focus chain
        return;
    }
    // #140, #730: motion: the hover hit path over [overlay, scene]
    else if (event.type == RawType::MouseMoved)
    {
        routeHover(in, ev);
        return;
    }
    // #363 - The cursor left the window. No further MouseMoved will arrive, so
    // whatever is hovered must be exited now or it stays hovered forever.
    //
    // #367 - Losing focus strands hover identically. The cursor may still be physically
    // over the window, but an unfocused window is delivered no MouseMoved, so the hover
    // walk never runs and the last hovered drawable stays lit while the game sits in the
    // background. Once unfocused we genuinely do not know where the pointer is, and
    // "hovering nothing" is the only truthful state to hold; the next MouseMoved after
    // focus returns restores hover.
    else if (event.type == RawType::MouseLeft || event.type == RawType::FocusLost)
    {
        // #590: an unfocused window may never receive the release of a held button, so the capture
        // ends here with the release of each button it holds. (Leaving the window does not end
        // it: the motion and the release made outside are what capture is for.)
        if (event.type == RawType::FocusLost && in.capture.buttons &&
            !releaseCapturedButtons(in, in.capture.buttons)) return;
        in.pointer_in_window = false;   // #730: no refresh until a motion places it again
        clearHover(in, in.hover_pos, in.hover_px);   // exits report the last hover position (#730: overlay's too)
        if (event.type == RawType::FocusLost) noteFocus(w, false);   // #591: after hover is cleared
        return;
    }
    else if (event.type == RawType::FocusGained)
    {
        noteFocus(w, true);   // #591
        return;
    }
    // #495 - Typed text: what a key press produced after layout, dead-key and IME
    // processing. Independent of on_key, which keeps reporting physical keys.
    else if (event.type == RawType::TextEntered)
    {
        dispatchText(in, ev);
        return;
    }
    else
        return;
}

std::shared_ptr<UIDrawable> GameEngine::mouseCaptureHolder()
{
    // main window: mcrfpy.mouse.capture
    return mouseCaptureHolder(mainWindow().input);
}

std::shared_ptr<UIDrawable> GameEngine::mouseCaptureHolder(mcrf::WindowInput& in)
{
    // A holder that no longer exists still owns its buttons' releases (they go to nobody), so
    // the state is kept until they arrive; it just has no holder to report.
    return in.capture.buttons ? in.capture.holder.lock() : nullptr;
}

std::shared_ptr<UIDrawable> GameEngine::userMouseCaptureHolder()
{
    auto holder = mouseCaptureHolder();
    // main window: mcrfpy.mouse.capture
    if (!holder || mainWindow().input.capture.window_space || mainWindow().overlay.contains(*holder)) return nullptr;
    return holder;
}

void GameEngine::leaveSceneInput(mcrf::EngineWindow& w)
{
    auto* pyscene = dynamic_cast<PyScene*>(currentScene(w));
    if (!pyscene) return;
    auto& in = w.input;
    clearSceneHover(in);                     // #730: the overlay's hover stays
    if (McRFPy_API::exitPending()) return;   // #557
    // #730: only a capture the scene holds ends with it.
    if (in.capture.buttons && !in.capture.window_space &&
        !releaseCapturedButtons(in, in.capture.buttons)) return;
    // #730 (plan 5): the scene keeps its focus while it is not current, but its drawable stops
    // getting keys: on_unfocus now, on_focus again when the scene is current again.
    pyscene->suspendFocus(w.input);
}

void GameEngine::enterSceneInput(mcrf::EngineWindow& w)
{
    if (McRFPy_API::exitPending()) return;   // #557
    if (auto* pyscene = dynamic_cast<PyScene*>(currentScene(w))) pyscene->resumeFocus(w.input);
}

bool GameEngine::releaseCapturedButtons(mcrf::WindowInput& in, unsigned mask)
{
    for (unsigned b = 0; b < mcrf::MouseButton::ButtonCount; ++b) {
        const unsigned bit = 1u << b;
        auto& capture = in.capture;
        if (!(mask & capture.buttons & bit)) continue;
        auto holder = capture.holder.lock();
        const bool window_space = capture.window_space;
        capture.buttons &= ~bit;
        if (!capture.buttons) capture = mcrf::WindowInput::Capture{};
        if (!holder) continue;   // it no longer exists: its release goes to nobody
        // The release the window never got, where the pointer was last known (#730: an event of
        // its own, with the next serial).
        mcrf::InputEvent ev;
        ev.kind = mcrf::InputKind::MouseButton;
        ev.window = in.id;
        ev.serial = ++in.event_serial;
        ev.mods = in.mods;
        ev.pos = ev.local = in.pointer;
        ev.pixel = in.pointer_px;
        ev.buttons_down = in.buttons_down & ~bit;
        ev.button = static_cast<mcrf::MouseButton>(b);
        ev.state = mcrf::KeyState::Released;
        deliverCaptured(*holder, ev, window_space);
        if (McRFPy_API::exitPending()) return false;
    }
    return true;
}

// ============================================================================
// #730 (plan 3): pointer routing over the window's roots, [engine overlay, current scene]
// ============================================================================

std::vector<mcrf::InputRoot> GameEngine::inputStack(mcrf::EngineWindow& w)
{
    std::vector<mcrf::InputRoot> stack;
    stack.push_back(w.overlay.inputRoot());
    if (auto* pyscene = dynamic_cast<PyScene*>(currentScene(w))) stack.push_back(pyscene->inputRoot());
    return stack;
}

void GameEngine::routeButton(mcrf::WindowInput& in, const mcrf::InputEvent& ev)
{
    mcrf::EngineWindow& w = window(in.id);   // #732 S5a: the window the button event happened in
    auto& capture = in.capture;
    const bool button = ev.button < mcrf::MouseButton::ButtonCount;
    const bool press = button && ev.state == mcrf::KeyState::Pressed;
    const unsigned bit = button ? 1u << ev.button : 0u;

    // #590: while a drawable holds the mouse capture, every button event is its own, wherever
    // the pointer is and whichever root it is under. Its last captured button's release ends it.
    if (button && capture.buttons) {
        auto holder = capture.holder.lock();
        if (holder || !press) {
            const bool window_space = capture.window_space;
            if (press) capture.buttons |= bit;
            else capture.buttons &= ~bit;
            if (!capture.buttons) capture = mcrf::WindowInput::Capture{};
            // A holder that no longer exists: the releases of its buttons go to nobody.
            if (holder) deliverCaptured(*holder, ev, window_space);
            // #730 (plan 5, S6): every press checks the focus. A press the capture takes is
            // part of the holder's gesture: it does not move the scene's focus. One a scene
            // holder takes is still a press outside the developer tools: it clears the
            // overlay's focus (D3); under an overlay holder the overlay's focus only re-checks.
            if (press && !McRFPy_API::exitPending()) {
                if (window_space) w.overlay.validFocus(in);
                else w.overlay.setFocus(in, nullptr);
                if (McRFPy_API::exitPending()) return;
                if (auto* pyscene = dynamic_cast<PyScene*>(currentScene(w))) pyscene->validFocus();
            }
            return;
        }
        capture = mcrf::WindowInput::Capture{};   // a press, and the holder is gone: a fresh click
    }

    // The engine overlay is the topmost layer of the one hit-test: an event its Click path
    // reaches is its own, consumed or not; the scene's focus is untouched.
    const mcrf::InputRoot overlay = w.overlay.inputRoot();
    const mcrf::InputEvent oev = mcrf::inRootSpace(overlay, ev);
    const mcrf::HitPath path = mcrf::hitTest(overlay, oev.pos, mcrf::HitClass::Click);
    if (!path.empty()) {
        // #730 (D3): a press on overlay content focuses its deepest drawable that handles a click
        // and keys or text, else nothing, before the press is dispatched (the scene's rule).
        // A press on a drawable that keeps the focus (a Button) leaves it where it is.
        if (press && !path.back().node->keepsFocusOnPress()) {
            std::shared_ptr<UIDrawable> focusable;
            for (auto it = path.rbegin(); it != path.rend() && !focusable; ++it)
                if (PyScene::takesFocusByClick(*it->node)) focusable = it->node;
            w.overlay.setFocus(in, focusable);
            if (McRFPy_API::exitPending()) return;   // #557
        }
        mcrf::bubbleButton(capture, overlay, path, oev, press, bit);
        return;
    }

    // Nothing in the overlay is interested: the scene's. A press there clears the overlay's
    // focus (D3): clicking the game gives the game the keyboard.
    if (press) {
        w.overlay.setFocus(in, nullptr);
        if (McRFPy_API::exitPending()) return;
    }
    if (auto* pyscene = dynamic_cast<PyScene*>(currentScene(w))) pyscene->routeButton(ev);
}

void GameEngine::routeScroll(mcrf::WindowInput& in, const mcrf::InputEvent& ev)
{
    mcrf::EngineWindow& w = window(in.id);   // #732 S5a: the window the wheel turned in
    // Wherever the pointer is, whatever holds the capture (plan 4.5: the wheel is never captured).
    const mcrf::InputRoot overlay = w.overlay.inputRoot();
    const mcrf::InputEvent oev = mcrf::inRootSpace(overlay, ev);
    const mcrf::HitPath path = mcrf::hitTest(overlay, oev.pos, mcrf::HitClass::Scroll);
    if (!path.empty()) {
        mcrf::bubble(overlay, path, oev, true);
        return;
    }
    if (auto* pyscene = dynamic_cast<PyScene*>(currentScene(w))) pyscene->routeScroll(ev);
}

void GameEngine::deliverCaptured(UIDrawable& holder, const mcrf::InputEvent& ev, bool window_space)
{
    // The holder is the target. `over`: a click here would reach the holder itself (it is the
    // target of its root's click hit path), which is when a grid reports the cell under the
    // pointer.
    const auto stack = inputStack(window(ev.window));   // #732 S5a: the event's window
    const mcrf::InputRoot* root = mcrf::rootOf(stack, holder);
    mcrf::InputRoot detached;
    detached.space = window_space ? mcrf::InputRoot::Space::Window : mcrf::InputRoot::Space::Game;
    mcrf::InputEvent e = mcrf::inRootSpace(root ? *root : detached, ev);
    mcrf::Vector2f local = e.pos;
    bool over = false;
    // #730: located whether or not its root is shown (a drag reads `local`); `over` needs it shown.
    e.located = root && mcrf::globalToLocal(*root, holder, e.pos, local);
    if (e.located && root->visible) {
        const mcrf::HitPath path = mcrf::hitTest(*root, e.pos, mcrf::HitClass::Click);
        over = !path.empty() && path.back().node.get() == &holder;
    }
    mcrf::deliver(holder, e, local, &holder, over);
}

namespace {
unsigned depthOf(const UIDrawable& d)
{
    unsigned n = 0;
    for (auto p = d.getParent(); p; p = p->getParent()) ++n;
    return n;
}
}  // namespace

void GameEngine::routeHover(mcrf::WindowInput& in, const mcrf::InputEvent& ev)
{
    in.hover_pos = ev.pos;   // #363: what a window leave reports
    in.hover_px = ev.pixel;
    hoverAt(in, ev, true);
}

void GameEngine::refreshOverlayHover(mcrf::EngineWindow& w)
{
    if (!w.overlay.takeHoverDirty()) return;
    auto& in = w.input;
    if (!in.pointer_in_window) return;   // the next motion into the window hit-tests anew
    const mcrf::Vector2u size = w.renderSize();
    if (in.pointer_px.x < 0.f || in.pointer_px.y < 0.f ||
        in.pointer_px.x >= static_cast<float>(size.x) || in.pointer_px.y >= static_cast<float>(size.y)) return;
    mcrf::InputEvent ev;
    ev.kind = mcrf::InputKind::MouseMove;
    ev.window = in.id;
    ev.serial = ++in.event_serial;   // an event of its own: it replaces the hover state
    ev.mods = in.mods;
    ev.pos = ev.local = in.pointer;
    ev.pixel = in.pointer_px;
    ev.buttons_down = in.buttons_down;
    in.hover_pos = ev.pos;
    in.hover_px = ev.pixel;
    hoverAt(in, ev, false);   // the pointer did not move: enters and exits only
}

void GameEngine::hoverAt(mcrf::WindowInput& in, const mcrf::InputEvent& ev, bool moves)
{
    const auto stack = inputStack(window(in.id));
    // The hover path: the overlay's if it has one (it covers the scene), else the scene's. The
    // passive sets (transparent drawables containing the point, reached before the target)
    // follow it, the overlay's first.
    const mcrf::InputRoot& overlay = stack.front();
    mcrf::HitPath path, passive, scene_passive;
    path = mcrf::hitTest(overlay, mcrf::pointIn(overlay, ev), mcrf::HitClass::Hover, &passive);
    const bool overlay_path = !path.empty();
    if (!overlay_path && stack.size() > 1)
        path = mcrf::hitTest(stack[1], mcrf::pointIn(stack[1], ev), mcrf::HitClass::Hover, &scene_passive);
    std::vector<HoverNow> now;
    now.reserve(path.size() + passive.size() + scene_passive.size());
    for (const auto& hop : path) now.push_back({hop.node, depthOf(*hop.node), overlay_path});
    for (const auto& hop : passive) now.push_back({hop.node, depthOf(*hop.node), true});
    for (const auto& hop : scene_passive) now.push_back({hop.node, depthOf(*hop.node), false});
    UIDrawable* target = path.empty() ? nullptr : path.back().node.get();
    hoverDiff(in, ev, std::move(now), target, moves);
}

void GameEngine::clearHover(mcrf::WindowInput& in, mcrf::Vector2f pos, mcrf::Vector2f pixel)
{
    mcrf::InputEvent ev;
    ev.kind = mcrf::InputKind::MouseExit;
    ev.window = in.id;
    ev.serial = ++in.event_serial;   // an event of its own: it replaces the hover state
    ev.mods = in.mods;
    ev.pos = ev.local = pos;
    ev.pixel = pixel;
    ev.buttons_down = in.buttons_down;
    hoverDiff(in, ev, {}, nullptr, false);
}

void GameEngine::clearSceneHover(mcrf::WindowInput& in)
{
    mcrf::InputEvent ev;
    ev.kind = mcrf::InputKind::MouseExit;
    ev.window = in.id;
    ev.serial = ++in.event_serial;
    ev.mods = in.mods;
    ev.pos = ev.local = in.pointer;
    ev.pixel = in.pointer_px;
    ev.buttons_down = in.buttons_down;
    // The overlay's part of the state is kept as it is (no hit-test: the pointer may be outside
    // the window); everything else leaves.
    const mcrf::EngineOverlay& overlay = window(in.id).overlay;
    std::vector<HoverNow> now;
    for (const auto& h : in.hover) {
        auto n = h.node.lock();
        if (n && h.window_space && (n == overlay.root() || overlay.contains(*n)))
            now.push_back({n, h.depth, true});
    }
    hoverDiff(in, ev, std::move(now), nullptr, false);
}

void GameEngine::hoverDiff(mcrf::WindowInput& in, const mcrf::InputEvent& ev, std::vector<HoverNow> now,
                           UIDrawable* target, bool moves)
{
    using mcrf::InputKind;
    auto in_now = [&](const UIDrawable* d) {
        for (const auto& n : now) if (n.node.get() == d) return true;
        return false;
    };

    // State first, callbacks second (review S2): the new state and every `hovered` bit are
    // committed before any callback runs, so a nested event (an injected motion, a scene switch)
    // diffs against it. `left` holds the drawables owed an exit; the dispatch keeps them alive.
    std::vector<HoverNow> left;
    std::vector<mcrf::WindowInput::Hovered> next;
    next.reserve(now.size());
    for (const auto& h : in.hover) {
        auto n = h.node.lock();
        if (!n) continue;
        if (in_now(n.get())) continue;
        n->hovered = false;
        if (h.notified) left.push_back({n, h.depth, h.window_space});
    }
    std::vector<HoverNow> entered;
    for (const auto& n : now) {
        bool notified = false;
        for (const auto& h : in.hover)
            if (h.node.lock() == n.node) { notified = h.notified; break; }
        if (!notified) entered.push_back(n);   // owed its enter (a nested event may have kept one owed)
        n.node->hovered = true;
        next.push_back({n.node, n.depth, notified, n.window_space});
    }
    in.hover = std::move(next);
    in.hover_serial = ev.serial;
    auto deeper = [](const HoverNow& a, const HoverNow& b) { return a.depth > b.depth; };
    auto outer = [](const HoverNow& a, const HoverNow& b) { return a.depth < b.depth; };
    std::stable_sort(left.begin(), left.end(), deeper);
    std::stable_sort(entered.begin(), entered.end(), outer);

    const auto stack = inputStack(window(in.id));
    auto handles = [](UIDrawable& d, InputKind k) {
        return ((d.inputInterest() | d.inputTracks()) & mcrf::inputBit(k)) != 0;
    };
    // `ev` in the space of the root `d` is under (or was, by `window_space`, when detached), and
    // `d`'s local position of it; false when `d` is under none of the roots.
    auto localize = [&](const UIDrawable& d, bool window_space, mcrf::InputEvent& e, mcrf::Vector2f& local) {
        const mcrf::InputRoot* root = mcrf::rootOf(stack, d);
        mcrf::InputRoot detached;
        detached.space = window_space ? mcrf::InputRoot::Space::Window : mcrf::InputRoot::Space::Game;
        e = mcrf::inRootSpace(root ? *root : detached, ev);
        local = e.pos;
        e.located = root && mcrf::globalToLocal(*root, d, e.pos, local);   // #730
        return e.located;
    };
    auto send = [&](UIDrawable& d, InputKind k, const mcrf::InputEvent& base, mcrf::Vector2f local, bool on_path) {
        mcrf::InputEvent e = base;
        e.kind = k;
        mcrf::deliver(d, e, local, target, on_path);
    };
    // The entry of `d` in the CURRENT state (a nested event may have replaced it), or null.
    auto entry = [&](const UIDrawable* d) -> mcrf::WindowInput::Hovered* {
        for (auto& h : in.hover) if (h.node.lock().get() == d) return &h;
        return nullptr;
    };

    // 1. Exits, deepest first, to every drawable that left and was entered, attached or not
    //    (row 20: removed or hidden while hovered). Owed whatever a nested event did since.
    for (const auto& l : left) {
        if (McRFPy_API::exitPending()) return;   // #557
        if (!handles(*l.node, InputKind::MouseExit)) continue;
        mcrf::InputEvent e;
        mcrf::Vector2f local;
        localize(*l.node, l.window_space, e, local);
        send(*l.node, InputKind::MouseExit, e, local, false);
    }

    // 2. Enters, outermost first, to the drawables that came and are still hovered (a nested
    //    event may have exited them already: then they are owed nothing) and still attached
    //    (S3). One detached by an earlier callback gets nothing and is no longer hovered.
    for (const auto& n : entered) {
        if (McRFPy_API::exitPending()) return;
        auto* h = entry(n.node.get());
        if (!h || h->notified) continue;
        mcrf::InputEvent e;
        mcrf::Vector2f local;
        if (!localize(*n.node, n.window_space, e, local)) {
            n.node->hovered = false;
            in.hover.erase(in.hover.begin() + (h - in.hover.data()));
            continue;
        }
        h->notified = true;
        if (handles(*n.node, InputKind::MouseEnter)) send(*n.node, InputKind::MouseEnter, e, local, true);
    }

    // 3. Moves, outermost first, to every hovered drawable, unless a nested event has replaced
    //    this state (its own moves are the current ones). The capture's holder gets its move
    //    once, below, wherever the pointer is (#590).
    if (!moves) return;
    auto holder = mouseCaptureHolder(in);
    std::vector<HoverNow> moved = now;
    std::stable_sort(moved.begin(), moved.end(), outer);
    for (const auto& n : moved) {
        if (McRFPy_API::exitPending() || in.hover_serial != ev.serial) return;
        if (n.node == holder || !handles(*n.node, InputKind::MouseMove)) continue;
        auto* h = entry(n.node.get());
        mcrf::InputEvent e;
        mcrf::Vector2f local;
        if (!h || !h->notified || !localize(*n.node, n.window_space, e, local)) continue;
        send(*n.node, InputKind::MouseMove, e, local, true);
    }
    if (!holder || McRFPy_API::exitPending() || in.hover_serial != ev.serial) return;
    // `over`: the holder is hovered, so a grid holder reports the cell under the pointer.
    mcrf::InputEvent e;
    mcrf::Vector2f local;
    const bool attached = localize(*holder, in.capture.window_space, e, local);
    const auto* h = entry(holder.get());
    e.kind = InputKind::MouseMove;
    mcrf::deliver(*holder, e, local, holder.get(), attached && h && h->notified);
}

bool GameEngine::filterDevInput(mcrf::WindowInput& in, const mcrf::platform::RawEvent& event)
{
    // #508: a keystroke is KeyPressed, the text it typed (TextEntered, possibly several code
    // points from one IME commit), then KeyReleased. The text of a swallowed hotkey is part
    // of the same keystroke; the next key event ends it, so later text (typeText) passes.
    if (event.type == RawType::TextEntered) {
        if (in.hotkey_text_pending) return true;
    } else if (event.type == RawType::KeyPressed || event.type == RawType::KeyReleased) {
        in.hotkey_text_pending = false;
    }

    // #732 plan Q8: the profiler and the developer tools are the main window's; their hotkeys
    // in any other window are the game's keys.
    // main window: the profiler and developer tools (plan Q8)
    if (in.id != mainWindow().id) return false;

    // #503: the profiler overlay exists wherever there is a window; headless
    // has none, so there F3 always reaches the game.
    if (!headless && profiler_key != mcrf::Key::Unknown &&
        (event.type == RawType::KeyPressed || event.type == RawType::KeyReleased) &&
        event.key == profiler_key) {
        // The text of every press of the hotkey, an auto-repeat's too, is the hotkey's (#730).
        if (event.type == RawType::KeyPressed) in.hotkey_text_pending = true;
        if (event.type == RawType::KeyPressed && !in.key_event_repeat) {  // #549: not on repeats
            if (!profilerOverlay) {
                if (loadEngineFont()) {
                    profilerOverlay = new ProfilerOverlay(Resources::font);
                } else {
                    // #648: no Python caller to raise to; say why the overlay can't open.
                    fprintf(stderr, "Profiler overlay: the engine font %s could not be loaded\n",
                            McRFPy_API::engineFontPath().string().c_str());
                }
            }
            if (profilerOverlay) profilerOverlay->toggle();
        }
        return true;  // the release is part of the same keystroke
    }
    // #730: the developer tools' hotkeys, on every build (D1: inert while the tools are
    // disabled, which is the headless default). A focused tool's other keys are not taken here:
    // they reach it through the engine overlay (routeOverlayKey, D3).
    if (!devToolsEnabled()) return false;
    if (event.type == RawType::KeyPressed || event.type == RawType::KeyReleased) {
        // A press toggles; an auto-repeat does not (#549). The text of either is the hotkey's
        // (#730: a held hotkey types nothing into the tool it opened, nor into the game).
        const bool press = event.type == RawType::KeyPressed;
        const bool toggle = press && !in.key_event_repeat;
        if (console_key != mcrf::Key::Unknown && event.key == console_key) {
            if (press) in.hotkey_text_pending = true;
            if (toggle) mainWindow().devtools.toggleConsole();
            return true;  // the release is part of the same keystroke
        }
        if (explorer_key != mcrf::Key::Unknown && event.key == explorer_key) {
            if (press) in.hotkey_text_pending = true;
            if (toggle) mainWindow().devtools.toggleExplorer();
            return true;
        }
    }
    return false;
}

void GameEngine::sUserInput()
{
    mcrf::platform::RawEvent event;
    // main window: no platform window: headless, nothing to poll
    while (mainWindow().platform && mcrf::platform::pollEvent(event))
    {
        const std::optional<mcrf::WindowId> window = windowForEvent(event.window);
        if (!window) continue;   // a window the engine does not have (#731 B6)
        routeEvent(event, /*injected=*/false, *window);
        if (McRFPy_API::exitPending()) return;  // #557: no more events once a handler asked to exit
    }
}

std::optional<mcrf::WindowId> GameEngine::windowForEvent(std::uint32_t platform_window_id) const
{
    if (platform_window_id == 0) return mcrf::WindowId{0};   // not said (a quit): the main window
    for (const auto& w : windows)
        if (w->platform && w->platform->id() == platform_window_id) return w->id;
    return std::nullopt;
}

std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>> GameEngine::scene_ui(std::string target)
{
    /* 
    // facts about maps
    // You just can't do this during scenes["new_menu"] being assigned.
    // main window: a debug print
    std::cout << "Current scene is: " << mainWindow().scene << ". Searching for: " << target << ".\n";
    std::cout << "scenes.size(): " << scenes.size() << std::endl;
    std::cout << "scenes.count(target): " << scenes.count(target) << std::endl;
    std::cout << "scenes.find(target): " << std::distance(scenes.begin(), scenes.find(target)) << std::endl;
    std::cout << "iterators: " << std::distance(scenes.begin(), scenes.begin()) << " " <<
        std::distance(scenes.begin(), scenes.end()) << std::endl;
    std::cout << "scenes.contains(target): " << scenes.contains(target) << std::endl;
    std::cout << "scenes[target]: " << (long)(scenes[target].get()) << std::endl;
    */
    if (scenes.count(target) == 0) return NULL;
    return scenes[target]->ui_elements;
}

void GameEngine::setWindowTitle(mcrf::EngineWindow& w, const std::string& title)
{
    w.title = title;
    if (!headless && w.platform) {
        w.platform->setTitleUtf8(title);  // #477: the backend converts
    }
}

void GameEngine::setVSync(bool enabled)
{
    // main window: mcrfpy.window.vsync (plan Q9)
    mainWindow().vsync = enabled;
    if (!headless && mainWindow().platform) {
        mainWindow().platform->setVsync(enabled);
    }
}

void GameEngine::setFramerateLimit(unsigned int limit)
{
    // main window: mcrfpy.window.framerate_limit (plan Q9)
    mainWindow().framerate_limit = limit;

#ifdef __EMSCRIPTEN__
    // For Emscripten: change loop timing dynamically
    if (limit == 0) {
        // Unlimited: use requestAnimationFrame (browser-controlled, typically 60fps)
        emscripten_set_main_loop_timing(EM_TIMING_RAF, 1);
    } else {
        // Specific FPS: use setTimeout with calculated interval
        int interval_ms = 1000 / limit;
        emscripten_set_main_loop_timing(EM_TIMING_SETTIMEOUT, interval_ms);
    }
#else
    // For desktop: the window's own limit
    if (!headless && mainWindow().platform) {
        mainWindow().platform->setFramerateLimit(limit);
    }
#endif
}

void GameEngine::setGameResolution(mcrf::EngineWindow& w, unsigned int width, unsigned int height) {
    const bool changed = w.game_resolution != mcrf::Vector2u(width, height);
    w.game_resolution = mcrf::Vector2u(width, height);
    w.updateViewport();
    // #749: a scene's own children live in the game resolution (the box `align` uses, the main
    // window's): the ones that keep themselves inside it re-fit, in every scene (one not shown
    // yet is shown at the new resolution).
    if (!changed || &w != &mainWindow()) return;
    std::vector<std::shared_ptr<UIDrawable>> tops;
    for (auto& [name, scene] : scenes)
        if (scene && scene->ui_elements) tops.insert(tops.end(), scene->ui_elements->begin(), scene->ui_elements->end());
    for (auto& d : tops) {   // a copy: a re-fit's on_resize may change the lists
        if (McRFPy_API::exitPending()) return;
        if (d) d->containerResized();
    }
}

void GameEngine::setViewportMode(mcrf::EngineWindow& w, ViewportMode mode) {
    w.viewport_mode = mode;
    w.updateViewport();
}

std::string GameEngine::getViewportModeString() const {
    // main window: mcrfpy.window.viewport_mode
    switch (mainWindow().viewport_mode) {
        case ViewportMode::Center:  return "center";
        case ViewportMode::Stretch: return "stretch";
        case ViewportMode::Fit:     return "fit";
    }
    return "unknown";
}

// #732 S5a: the view (viewportFraction, gameViewFor), the coordinate mappings and
// updateViewport are per window: EngineWindow.cpp.

// #153 - Headless simulation control: step() advances simulation time
float GameEngine::step(float dt) {
    // In windowed mode, step() is a no-op
    if (!headless) {
        return 0.0f;
    }

    float actual_dt;
    int advance_ms;

    if (dt < 0) {
        // dt < 0 means "advance to next event"
        // Find the minimum time until next timer fires
        int min_remaining = INT_MAX;

        for (auto& [name, timer] : timers) {
            if (timer && timer->isActive()) {
                int remaining = timer->getRemaining(simulation_time);
                if (remaining > 0 && remaining < min_remaining) {
                    min_remaining = remaining;
                }
            }
        }

        // Also consider animations - find minimum time to completion
        // AnimationManager doesn't expose this, so we'll just step by 1ms if no timers
        if (min_remaining == INT_MAX) {
            // No pending timers - check if there are active animations
            // Step by a small amount to advance any running animations
            min_remaining = 1;  // 1ms minimum step
        }

        actual_dt = static_cast<float>(min_remaining) / 1000.0f;  // Convert to seconds
        advance_ms = min_remaining;
    } else {
        // Advance by specified amount
        actual_dt = dt;
        advance_ms = static_cast<int>(dt * 1000.0f);  // Convert seconds to ms
    }

    return runSimFrame(advance_ms, actual_dt);
}

// #396 - Advance the clock by exactly `ms` and run ONE simulation frame.
//
// step() and advance() share this body so there is exactly one place that moves
// simulation_time and exactly one definition of "a simulation frame". `ms` is applied to
// the clock as an integer (no float round-trip, so advance() lands on timer boundaries
// exactly), while `dt_seconds` is the value the frame reports to animations and
// Scene.update() -- step(float) still passes through the caller's own float unchanged.
float GameEngine::runSimFrame(int ms, float actual_dt) {
    // Timer callbacks run in here; a screenshot they take draws the state as it is then (#568).
    struct FrameScope {  // restores what it found (always false now: a frame cannot be re-entered, #551)
        bool& flag;
        bool saved;
        explicit FrameScope(bool& f) : flag(f), saved(f) { flag = true; }
        ~FrameScope() { flag = saved; }
    } frameScope(in_frame);
    simulation_time += ms;

    // #350: step() is a full SIMULATION frame -- everything doFrame() does except
    // render and input, which are deliberately not on the clock (render costs zero
    // simulation time; see renderScene()). Previously step() advanced only animations
    // and timers, so under step() a Scene.update() override never fired, scene
    // transitions never progressed or completed, and current_frame never advanced --
    // headless behaved measurably differently from a real frame.
    metrics.beginSimFrame();

    // #564: a terminal key press held back for its text (none came) goes out now.
    TerminalLayer::flushPendingKeys();
    if (McRFPy_API::exitPending()) return actual_dt;

    // C++ scene update: each window's scene, in id order (#732 S5a)
    for (size_t i = 0; i < windows.size(); ++i) {
        currentScene(*windows[i])->update();
        refreshOverlayHover(*windows[i]);   // #730: overlay content changed under a still pointer
        if (McRFPy_API::exitPending()) return actual_dt;
    }

    // Timers run on simulation_time (not runtime): step() is the deterministic headless
    // clock, which is the whole point of driving time explicitly from a test.
    // #557: after a callback raised SystemExit nothing else in the frame runs; step() hands
    // the exit to its caller (see _step).
    testTimers(simulation_time);
    if (McRFPy_API::exitPending()) return actual_dt;
    TerminalLayer::tickAll(simulation_time);  // #550: terminal blink phases, deterministic under step()
    mcrf::WidgetClock::tickAll(simulation_time);  // #730: widget presentation timing

    // Python Scene.update(dt) hook -- the originally-filed omission
    {
        ScopedTimer pyTimer(metrics.pythonScriptTime);
        // #732 S5a: every window's scene, in id order
        for (size_t i = 0; i < windows.size() && !McRFPy_API::exitPending(); ++i)
            McRFPy_API::updatePythonScene(windows[i]->scene, actual_dt);
    }
    if (McRFPy_API::exitPending()) return actual_dt;
    mcrf::audio::sweep();  // #440: release sounds that finished playing

    // Update animations with the whole dt. The old `< 10.0f` "sanity check" made a wide
    // step() silently drop a running animation's progress (#397).
    if (actual_dt > 0.0f) {
        ScopedTimer animTimer(metrics.animationTime);
        AnimationManager::getInstance().update(actual_dt);
    }
    if (actual_dt > 0.0f) UIParticleEmitter::tickAll(actual_dt);  // #107: particles, deterministic under step()
    if (McRFPy_API::exitPending()) return actual_dt;
    // #634: 3D entity walks and skeletal animation, on the same clock as the animations
    mcrf::Viewport3D::updateAll(actual_dt);
    if (McRFPy_API::exitPending()) return actual_dt;

    // Advance scene transitions, and finalize them when complete. Without this a
    // transition started headlessly would never end, and the scene never changed.
    // #732 S5a: each window's.
    for (size_t i = 0; i < windows.size(); ++i) {
        if (windows[i]->transition.type != TransitionType::None) advanceTransition(*windows[i], actual_dt);
        if (McRFPy_API::exitPending()) return actual_dt;   // #557
    }

    metrics.endSimFrame();
    metrics.updateFrameTime(actual_dt * 1000.0f);  // ms

    // #219 safe window for background threads, in headless too.
    //
    // doFrame() opens this window after display() (see renderScene's caller); a
    // simulation frame never gets there, so before this a background thread that
    // entered `with mcrfpy.lock():` under a step()/advance()-driven main loop blocked
    // in FrameLock::acquire() forever -- the condition variable it waits on was only
    // ever signalled from the render path. Headless is the mode embedders drive a
    // world from, so it is precisely the mode where a bus/worker thread needs to
    // hand mutations back safely.
    //
    // Placed after the frame's work and before currentFrame++, matching doFrame():
    // lock holders observe a fully-settled frame, and the main thread parks here (GIL
    // released) until every holder is done. Guarded by hasWaiting(), so the no-threads
    // case is one relaxed atomic load per frame.
    parkForLockHolders();

    currentFrame++;

    return actual_dt;
}

// #396 - Advance the clock by exactly `ms`, honoring EVERY timer interval in the span.
//
// step(dt) is one frame, and one frame tests each timer at most once: a single step of
// 10000ms fires a 1000ms repeating timer ONCE, not ten times, and (because Timer::test
// stamps last_ran = now) silently re-phases it to the end of the step. That makes a wide
// step lossy -- fine for "run a frame", wrong for "let ten seconds pass".
//
// advance() closes that gap by walking the span boundary by boundary: it repeatedly finds
// the nearest pending timer deadline inside the remaining span and runs one simulation
// frame that lands exactly on it, then a final frame for any residual. Because each frame
// lands exactly on last_ran + interval, Timer::test's last_ran = now is exact and no phase
// drift accumulates -- the residual is carried, not discarded.
//
// This is a loop over step()'s own frame body, NOT a second clock: simulation_time is
// still the only counter and runSimFrame() is still the only thing that moves it.
int GameEngine::advance(int ms) {
    // In windowed mode, advance() is a no-op (same contract as step())
    if (!headless) {
        return 0;
    }
    if (ms <= 0) {
        // Zero (or nothing) to advance: the clock does not move and no frame runs.
        // Use step(0.0) to run a frame without advancing time.
        return 0;
    }

    const int target = simulation_time + ms;

    while (simulation_time < target) {
        // Nearest timer deadline strictly ahead of now, clamped to the end of the span.
        int next = target;
        for (auto& [name, timer] : timers) {
            if (timer && timer->isActive()) {
                int remaining = timer->getRemaining(simulation_time);
                // remaining <= 0 means the timer is ALREADY overdue at the current
                // instant; it is not a future boundary. It fires at the end of the next
                // frame regardless, which is no later than it would have fired anyway.
                if (remaining > 0 && simulation_time + remaining < next) {
                    next = simulation_time + remaining;
                }
            }
        }

        // next > simulation_time always (target > simulation_time in the loop condition,
        // and every candidate boundary uses remaining > 0), so this terminates.
        const int delta = next - simulation_time;
        runSimFrame(delta, static_cast<float>(delta) / 1000.0f);
        if (McRFPy_API::exitPending()) break;  // #557: no frame after an exit request
    }

    return ms;
}

// #153 - Render the current state on demand, advancing NO simulation time (#341/#350).
// Rendering is orthogonal to the clock: any state can be drawn at any moment. This is
// the path a screenshot takes, and -- since step() deliberately never renders -- it is
// how a headless script gets real render metrics without the clock moving. Draws into the
// current render target; captureFrame() points that at an offscreen texture first.
void GameEngine::renderScene(mcrf::EngineWindow& w, const mcrf::render::Target* target,
                             const mcrf::render::View& view) {
    if (!target) requireBackbuffer();   // #451

    RenderScope renderScope(render_in_progress);
    // get_metrics() is the main window's render (#341), as in renderWindow().
    // main window: get_metrics()
    const bool main = &w == &mainWindow();
    if (main) metrics.beginRender();

    // Handle scene transitions
    if (w.transition.type != TransitionType::None) {
        w.transition.update(0);  // Don't advance transition time, just render current state
        auto pass = target ? w.context->beginPass(*target, w.clearColor(), view)
                           : w.context->beginBackbufferPass(w.clearColor(), view);
        w.transition.render(*w.context);
    } else {
        // Normal scene rendering
        drawCurrentScene(w, target, view);
    }

    if (main) metrics.endRender();
}

// #584: see GameEngine.h.
int GameEngine::saveStartupScreenshot() {
    const std::string path = config.screenshot_path.empty() ? "screenshot.png" : config.screenshot_path;
    mcrf::Image image;
    if (!captureFrame(image)) {   // a Python error is set
        PyErr_Print();
        std::cerr << "mcrogueface: --screenshot: could not draw the scene for '" << path << "'"
                  << std::endl;
        return 1;
    }
    // The draw printed a callback error, which failed the run (#569: no frame is running, so
    // it was printed and latched, not deferred): the image is not the scene the script set
    // up, so it is not written.
    if (McRFPy_API::shouldExit()) {
        std::cerr << "mcrogueface: --screenshot: the scene did not draw cleanly (error above); '"
                  << path << "' not written" << std::endl;
        const int code = McRFPy_API::exit_code.load();
        return code != 0 ? code : 1;
    }
    std::string why;
    if (!image.saveToFile(path, &why)) {
        std::cerr << "mcrogueface: --screenshot: could not write '" << path << "': " << why << std::endl;
        return 1;
    }
    return 0;
}

// #568: see GameEngine.h. Draw, then capture -- the same rule in every mode and context.
bool GameEngine::captureFrame(mcrf::EngineWindow& w, mcrf::Image& out, bool with_overlay,
                              bool premultiplied) {
    return runOnDeviceThread("screenshot",
                             [&] { return captureOnDeviceThread(w, out, with_overlay, premultiplied); });
}

bool GameEngine::captureOnDeviceThread(mcrf::EngineWindow& w, mcrf::Image& out, bool with_overlay,
                                       bool premultiplied) {
    requireBackbuffer();  // raises NoDisplayError here, before any state is touched
    if (render_in_progress) {
        // From inside a render pass (a warnings hook run by a first-draw TextureWarning, in
        // the capture's own render or in a normal frame's): the frame is half drawn, and
        // rendering again would recurse. There is no complete frame to capture.
        PyErr_SetString(PyExc_RuntimeError,
            "screenshot requested while a frame is being rendered (for example from a "
            "warnings hook): there is no complete frame to capture yet");
        return false;
    }

    // Headless: the backbuffer is already an offscreen texture. Windowed: draw into an
    // offscreen target the size of the window, through the same view (so letterboxing
    // matches the window), and leave the window alone.
    const mcrf::Vector2u size = w.renderSize();
    const mcrf::render::Target* target = nullptr;
    if (!headless) {
        if (!w.capture_target || w.capture_target.size() != size) {
            try {
                w.capture_target = mcrf::render::Target::create(size);
            } catch (const mcrf::render::DeviceError&) {
                PyErr_Format(PyExc_RuntimeError,
                    "screenshot: could not create a %ux%u offscreen render target", size.x, size.y);
                return false;
            }
        }
        target = &w.capture_target;
    }
    try {
        // #755 S12: inside the try, so a device that cannot draw at all (the null backend's
        // acquireBackbuffer) is this call's RuntimeError.
        renderScene(w, target, w.gameViewFor(size));
        if (with_overlay && !w.overlay.empty()) {   // a second pass, as doFrame draws it
            const mcrf::render::View v = w.overlay.view(size);
            auto pass = target ? w.context->beginPass(*target, std::nullopt, v)
                               : w.context->beginBackbufferPass(std::nullopt, v);
            w.overlay.draw(*w.context);
        }
        // #755: the readback; false with a RuntimeError set when the device cannot read.
        out = w.context->read(target ? target->handle() : mcrf::render::TextureHandle{},
                                   mcrf::IntRect(0, 0, int(size.x), int(size.y)));
        // #732 S2: a transparent window's frame is premultiplied; a screenshot is straight alpha.
        if (w.transparent && !premultiplied) out.unpremultiply();
        return true;
    } catch (const mcrf::render::DeviceError& e) {
        PyErr_Format(PyExc_RuntimeError, "screenshot: %s", e.what());
        return false;
    }
}

// #755 S5: see GameEngine.h.
bool GameEngine::runOnDeviceThread(const char* what, const std::function<bool()>& work) {
    if (mcrf::render::onDeviceThread()) return work();
    if (!FrameLock::heldByCurrentThread()) {
        PyErr_Format(PyExc_RuntimeError,
            "%s: called on a thread other than the engine's main thread without holding "
            "mcrfpy.lock(); rendering happens on the main thread, which does it for a thread "
            "inside a `with mcrfpy.lock():` block", what);
        return false;
    }
    bool ok = false;
    PyObject* raised = nullptr;          // the Python exception `work` set, handed over
    std::exception_ptr thrown;           // or the C++ one it threw
    FrameLock::DeviceTask task;
    task.run = [&] {
        try {
            ok = work();
        } catch (...) {
            thrown = std::current_exception();
        }
        if (!ok && PyErr_Occurred()) raised = PyErr_GetRaisedException();
    };
    if (!frameLock.post(&task)) {
        PyErr_Format(PyExc_RuntimeError,
            "%s: this thread holds mcrfpy.lock(), but the thread waiting for it is not the "
            "engine's main thread (another thread drives the clock with step()/advance()), so "
            "nothing can render for it; call it on the main thread", what);
        return false;
    }
    Py_BEGIN_ALLOW_THREADS
    frameLock.waitFor(&task);
    Py_END_ALLOW_THREADS
    if (thrown) {
        Py_XDECREF(raised);
        std::rethrow_exception(thrown);
    }
    if (raised) PyErr_SetRaisedException(raised);
    return ok;
}

void GameEngine::parkForLockHolders() {
    if (!frameLock.hasWaiting()) return;
    frameLock.openWindow(mcrf::render::onDeviceThread());
    // Release the GIL so waiting threads can run their mcrfpy.lock() blocks; take it back
    // only to run a holder's DeviceTask (#755 S5).
    Py_BEGIN_ALLOW_THREADS
    while (FrameLock::DeviceTask* task = frameLock.closeWindowOrTask()) {
        Py_BLOCK_THREADS
        task->run();
        Py_UNBLOCK_THREADS
        frameLock.finished(task);
    }
    Py_END_ALLOW_THREADS
}
