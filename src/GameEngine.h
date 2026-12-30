#pragma once

#include <bitset>
#include "Common.h"
#include "render/Geometry.h"   // #755 S3: the profiler's background
#include "render/RenderContext.h"   // #755: what render() draws through
#include "render/RenderDevice.h"
#include "render/text/TextLayout.h"   // #755 S7: the profiler's text
#include <climits>
#include "Scene.h"
#include "McRFPy_API.h"
#include "Timer.h"
#include "PyCallable.h"
#include "McRogueFaceConfig.h"
#include "render/Texture.h"   // #755 S5: render::Target
#include "SceneTransition.h"
#include "Profiler.h"
#include "InputEvent.h"
#include "EngineClock.h"
#include "platform/Platform.h"
#include "EngineOverlay.h"
#include "devtools/DevTools.h"
#include "EngineWindow.h"   // #731 B6: what is per window
#include <optional>
#include <deque>
#include <functional>
#include <memory>
#include <sstream>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <thread>

/**
 * @brief Performance profiling metrics structure
 *
 * Tracks frame timing, render counts, and detailed timing breakdowns.
 * Used by GameEngine, ProfilerOverlay (F3), and BenchmarkLogger.
 */
struct ProfilingMetrics {
    float frameTime = 0.0f;          // Current frame time in milliseconds
    float avgFrameTime = 0.0f;       // Average frame time over last N frames
    int fps = 0;                     // Frames per second
    int drawCalls = 0;               // Draw calls per frame
    int uiElements = 0;              // Number of UI elements rendered
    int visibleElements = 0;         // Number of visible elements

    // Detailed timing breakdowns (added for profiling system)
    float gridRenderTime = 0.0f;     // Time spent rendering grids (ms)
    float entityRenderTime = 0.0f;   // Time spent rendering entities (ms)
    float fovOverlayTime = 0.0f;     // Time spent rendering FOV overlays (ms)
    float pythonScriptTime = 0.0f;   // Time spent in Python callbacks (ms)
    float animationTime = 0.0f;      // Time spent updating animations (ms)
    float workTime = 0.0f;           // Total work time before display/sleep (ms)

    // Grid-specific metrics
    int gridCellsRendered = 0;       // Number of grid cells drawn this frame
    int gridChunksRepainted = 0;     // Layer chunk textures repainted this frame (#536)
    // #618: heightmap terrain chunk stats, summed over every Viewport3D rendered this frame
    int meshTerrainDraws = 0;
    int meshChunksTotal = 0;
    int meshChunksVisible = 0;
    int meshChunksCulled = 0;
    int entitiesRendered = 0;        // Number of entities drawn this frame
    int totalEntities = 0;           // Total entities in scene

    // Frame time history for averaging
    static constexpr int HISTORY_SIZE = 60;
    float frameTimeHistory[HISTORY_SIZE] = {0};
    int historyIndex = 0;
    int historyCount = 0;             // #341: frames recorded so far, capped at HISTORY_SIZE

    /**
     * @brief Per-frame values from the last COMPLETED frame (#341).
     *
     * The counters above are live accumulators: they are zeroed at the top of the
     * frame and filled during render(), which runs AFTER every Python callback.
     * A script calling get_metrics() therefore always read zeros. These published
     * copies hold the previous frame's totals, which is what Python should see.
     *
     * In-engine consumers that run after render() (ProfilerOverlay, BenchmarkLogger)
     * keep reading the live values -- they are fresher and already correct there.
     */
    struct PublishedFrame {
        int drawCalls = 0;
        int uiElements = 0;
        int visibleElements = 0;
        int gridCellsRendered = 0;
        int gridChunksRepainted = 0;
        int meshTerrainDraws = 0;
        int meshChunksTotal = 0;
        int meshChunksVisible = 0;
        int meshChunksCulled = 0;
        int entitiesRendered = 0;
        int totalEntities = 0;
        float gridRenderTime = 0.0f;
        float entityRenderTime = 0.0f;
        float fovOverlayTime = 0.0f;
        float pythonScriptTime = 0.0f;
        float animationTime = 0.0f;
    } published;

    void updateFrameTime(float deltaMs) {
        frameTime = deltaMs;
        frameTimeHistory[historyIndex] = deltaMs;
        historyIndex = (historyIndex + 1) % HISTORY_SIZE;
        if (historyCount < HISTORY_SIZE) ++historyCount;

        // Average over frames actually recorded. Dividing by the full HISTORY_SIZE
        // while the zero-initialized buffer is still filling diluted the average and
        // reported a wildly inflated FPS for the first 60 frames (#341).
        float sum = 0.0f;
        for (int i = 0; i < historyCount; ++i) {
            sum += frameTimeHistory[i];
        }
        avgFrameTime = historyCount > 0 ? sum / historyCount : 0.0f;
        // Saturate: a tiny step(dt) gives a rate past INT_MAX, and that cast is UB (#460).
        const double rate = avgFrameTime > 0 ? 1000.0 / avgFrameTime : 0.0;
        fps = rate >= static_cast<double>(INT_MAX) ? INT_MAX : static_cast<int>(rate);
    }

    // #341/#350: simulation and rendering are separate passes with separate metrics.
    //
    // Rendering costs zero simulation time and can happen at any moment (a screenshot
    // renders arbitrary state without advancing the clock), so the render counters are
    // owned by the render pass and the simulation timings by the step/frame pass.
    // Keeping them separate means a step() cannot wipe the counters from the last
    // render, and a render cannot disturb the simulation clock.

    void beginRender() {
        drawCalls = 0;
        uiElements = 0;
        visibleElements = 0;
        gridCellsRendered = 0;
        gridChunksRepainted = 0;
        meshTerrainDraws = meshChunksTotal = meshChunksVisible = meshChunksCulled = 0;
        entitiesRendered = 0;
        totalEntities = 0;
        gridRenderTime = 0.0f;
        entityRenderTime = 0.0f;
        fovOverlayTime = 0.0f;
    }

    void endRender() {
        published.drawCalls = drawCalls;
        published.uiElements = uiElements;
        published.visibleElements = visibleElements;
        published.gridCellsRendered = gridCellsRendered;
        published.gridChunksRepainted = gridChunksRepainted;
        published.meshTerrainDraws = meshTerrainDraws;
        published.meshChunksTotal = meshChunksTotal;
        published.meshChunksVisible = meshChunksVisible;
        published.meshChunksCulled = meshChunksCulled;
        published.entitiesRendered = entitiesRendered;
        published.totalEntities = totalEntities;
        published.gridRenderTime = gridRenderTime;
        published.entityRenderTime = entityRenderTime;
        published.fovOverlayTime = fovOverlayTime;
    }

    void beginSimFrame() {
        pythonScriptTime = 0.0f;
        animationTime = 0.0f;
    }

    void endSimFrame() {
        published.pythonScriptTime = pythonScriptTime;
        published.animationTime = animationTime;
    }
};

/**
 * @brief Thread synchronization primitive for safe UI updates from background threads (#219)
 *
 * Allows background Python threads to safely update UI objects by waiting for
 * a "safe window" between frames when the main thread is not iterating the scene graph.
 *
 * The window is opened once per frame in BOTH frame paths: doFrame() (windowed, after
 * display()) and runSimFrame() (headless, driven by mcrfpy.step()/advance()). It must
 * stay that way -- a mode that never opens the window blocks lock() holders forever,
 * since acquire() waits on a condition variable with no timeout.
 *
 * Usage from Python:
 *   with mcrfpy.lock():
 *       frame.x = new_value  # Safe to modify UI here
 *
 * Mutation only, inside the block: the main thread is parked until every holder
 * returns, so I/O or a blocking wait under the lock stalls the whole engine.
 */
class FrameLock {
public:
    struct DeviceTask;   // #755 S5, below
private:
    std::mutex mtx;
    std::condition_variable cv;
    uint64_t epoch = 0;          // #410: bumped by openWindow(); deferred waiters wait for a change
    int eligible = 0;            // #410: waiters owed service in the current window (under mtx)
    std::atomic<int> waiting{0}; // blocked in acquire(); written under mtx
    std::atomic<int> active{0};
    // Cumulative counters (#535), written under mtx, readable from any thread: the
    // load-independent way to observe the barrier (counts and ordering, not time).
    std::atomic<uint64_t> windows_opened{0};
    std::atomic<uint64_t> admissions_total{0};
    // #556: set once, never cleared. After it, acquire() admits no new holder.
    std::atomic<bool> closed{false};
    // #755 S5: the window's opener runs posted DeviceTasks (under mtx).
    bool serving = false;
    std::deque<DeviceTask*> tasks;

public:
    /// Threads currently blocked in acquire() (0 when none).
    int waitingCount() const { return waiting.load(); }
    /// Safe windows opened since engine start (one per frame that had a waiter).
    uint64_t windowsOpened() const { return windows_opened.load(); }
    /// Holders admitted since engine start (nested acquires are not counted).
    uint64_t admissions() const { return admissions_total.load(); }

    /**
     * @brief Acquire the lock, blocking until safe window opens
     *
     * Called by mcrfpy.lock().__enter__. Releases GIL while waiting.
     * @return false, without taking the lock, once shutdown() has been called (#556): a
     *         thread parked here is woken and refused, and so is every later caller.
     */
    bool acquire();

    /**
     * @brief Stop granting the lock for good: the engine is shutting down (#556)
     *
     * CPython joins non-daemon threads at exit, after the frame loop has stopped, so the
     * window a waiter is parked for never opens again. Wakes every waiter, which fails its
     * acquire(); later acquires fail at once. It never grants: the main thread is no longer
     * parked, so a grant would run a mutation against a world nobody synchronises with.
     * Called before the thread join on every exit path.
     */
    void shutdown();
    bool isShutdown() const { return closed.load(); }

    /**
     * @brief Release the lock
     *
     * Called by mcrfpy.lock().__exit__
     */
    void release();

    /**
     * @brief Open the safe window, allowing waiting threads to proceed
     *
     * Called once per frame by doFrame() (windowed) and runSimFrame() (headless), through
     * GameEngine::parkForLockHolders(). `serve_tasks`: the opener is the render device's
     * thread and runs the DeviceTasks holders post while it waits (#755 S5).
     */
    void openWindow(bool serve_tasks = false);

    /**
     * @brief Close the safe window, waiting for all active threads to finish
     *
     * Called once per frame by doFrame() (windowed) and runSimFrame() (headless),
     * before the main thread resumes
     */
    void closeWindow();

    /**
     * #755 S5: work a lock holder needs done on the render device's thread (a screenshot,
     * Sprite(snapshot=)): device calls are made on that thread only (render/Texture.h). The
     * device thread opened the window and is parked in it, so it runs the task, with the
     * GIL, while the holder waits; nothing else touches the world meanwhile, exactly as if
     * the holder had rendered itself.
     */
    struct DeviceTask {
        std::function<void()> run;   // on the device thread, with the GIL
        bool done = false;           // under mtx
    };
    // Called by a holder: hand `task` to the thread parked in this window. False (nothing
    // posted) when that thread does not serve tasks (it is not the device thread).
    bool post(DeviceTask* task);
    // Called by the poster, GIL released: wait until `task` has run.
    void waitFor(DeviceTask* task);
    // closeWindow() for an opener that serves tasks: returns the next posted task to run
    // (then finished(task) once it has), or nullptr once the window has closed.
    DeviceTask* closeWindowOrTask();
    void finished(DeviceTask* task);

    /**
     * @brief Check if any threads are waiting for the lock
     */
    bool hasWaiting() const { return waiting.load() > 0; }

    /**
     * @brief Does the CALLING thread currently hold the frame lock? (B7 / #395)
     *
     * Per-thread, not global: `active` counts holders across all threads and cannot
     * answer "am I one of them". The depth is a counter rather than a flag because
     * `with mcrfpy.lock():` nests legally -- an inner acquire() succeeds while the
     * safe window is already open, so a flag would clear on the inner release and
     * report a still-holding thread as free.
     *
     * The main thread never acquires (mcrfpy.lock() is a documented no-op there,
     * src/PyLock.cpp), so its depth stays 0 and this correctly answers false. That
     * is why `with mcrfpy.lock(): mcrfpy.step()` on the main thread keeps working:
     * there is no lock held, so there is nothing to re-enter.
     */
    static bool heldByCurrentThread() { return depth() > 0; }

private:
    // Function-local static, not a namespace-scope thread_local: construction on
    // first use with no static-initialisation-order dependency on any other
    // translation unit (same reasoning as mcrf::EngineRandom, #394).
    static int& depth() { static thread_local int d = 0; return d; }
};

class GameEngine
{
public:
    // Forward declare nested class so private section can use it
    class ProfilerOverlay;

    // Viewport modes (#731 B6: per window, src/EngineWindow.h)
    using ViewportMode = mcrf::ViewportMode;

private:
    // #755: the render device (plan-755 §2.2-2.3), made by render::createDevice()
    // (render/DeviceFactory.h); every window's surface is on it (#731 B6, Q9).
    std::unique_ptr<mcrf::render::RenderDevice> render_device;
    // #731 B6: the windows (src/EngineWindow.h): each has its platform window (null headless),
    // its surface on the device and its RenderContext, input, overlay, developer tools,
    // current scene and view settings. One today, window 0; built in the constructor, before
    // anything reads it, and never empty after. Declared after the device, so destroyed
    // before it: a window's context and targets name the device's objects.
    std::vector<std::unique_ptr<mcrf::EngineWindow>> windows;
    // #755 S5: the current scene of `w` drawn in one pass on `target` (null: the window's
    // backbuffer), cleared to w.clearColor() (#732 S2), in `view`, through the window's context (#732 S5a).
    void drawCurrentScene(mcrf::EngineWindow& w, const mcrf::render::Target* target,
                          const mcrf::render::View& view);
    // #451: a draw into the headless backbuffer needs a display. Throws mcrf::NoDisplayError.
    void requireBackbuffer() const;
    // #568: captureFrame()'s work, on the device thread.
    bool captureOnDeviceThread(mcrf::EngineWindow& w, mcrf::Image& out, bool with_overlay,
                               bool premultiplied);
    // #732 S5a: the parts of a frame that are per window. advanceTransition: move `w`'s scene
    // transition on by dt and finish it when complete (doFrame, runSimFrame). renderWindow: draw
    // `w`'s scene (or its transition), then the profiler (main window only) and its engine
    // overlay, into its backbuffer (doFrame).
    bool advanceTransition(mcrf::EngineWindow& w, float dt);   // true: it completed (finished)
    void renderWindow(mcrf::EngineWindow& w);
    // #732 S5a: once per frame, after every window presented: sleep out what is left of the
    // frame limit (the main window's framerate_limit; the frame loop's). Nothing headless.
    void paceFrame();
    // #219: open the frame lock's window for waiting threads and park until they are done;
    // the device thread runs their DeviceTasks meanwhile (#755 S5).
    void parkForLockHolders();

    std::map<std::string, std::shared_ptr<Scene>> scenes;
    bool running = true;
    bool paused = false;
    int currentFrame = 0;
    bool in_frame = false;        // inside doFrame()/runSimFrame(): timers and callbacks run here
    bool render_in_progress = false;      // doFrame()/renderScene() is drawing: no capture now
    struct RenderScope {  // restores the previous value; end() leaves the render early
        bool& flag;
        bool saved;
        bool active = true;
        explicit RenderScope(bool& f) : flag(f), saved(f) { flag = true; }
        void end() { if (active) { flag = saved; active = false; } }
        ~RenderScope() { end(); }
    };
    mcrf::Clock clock;
    float frameTime;
    
    bool headless = false;
    McRogueFaceConfig config;
    bool cleaned_up = false;

    // #153, #824 - THE simulation clock, in milliseconds: timers, their runtime argument,
    // terminal blink and widget timing read it in both modes. Headless, step()/advance()
    // move it; windowed, each frame moves it by its dt (advanceSimulationClock).
    int simulation_time = 0;
    double simulation_carry_ms = 0.0;  // #824: sub-ms rest of the live frames' dt, carried
    // #839: the frame clock is running (run()'s loop), and whether frameTime is still to be added
    // to simulation_time (between the frame clock's reading and the next frame's advance).
    bool live_clock = false;
    bool frame_dt_pending = false;
    bool simulation_clock_paused = false;  // True when simulation is paused (waiting for step())
    
    // (#732 S5a: the scene transition, the game view and the coordinate mappings are per
    // window: EngineWindow::transition, gameViewFor(), windowToGameCoords(), updateViewport().)

    // Profiling overlay
    bool showProfilerOverlay = false;         // F3 key toggles this
    int overlayUpdateCounter = 0;             // Only update overlay every N frames
    ProfilerOverlay* profilerOverlay = nullptr; // The actual overlay renderer

    // #219 - Thread synchronization for background Python threads
    FrameLock frameLock;
    std::thread::id main_thread_id;  // For detecting if lock() is called from main thread

    // #397 - The one timer pass, shared by doFrame() and runSimFrame(): fires every due
    // timer (catching up once per elapsed interval, see Timer::test) and drops stopped ones.
    void testTimers(int now);

    // #824 - a live frame advances simulation_time by its dt (carrying the sub-ms rest).
    void advanceSimulationClock(float dt);

    // #396 - The single simulation-frame implementation shared by step() and advance().
    // ms is the exact integer millisecond advance applied to simulation_time; actual_dt
    // is what the frame reports to animations/Scene.update(). They are passed separately
    // so step(float) can keep handing callers the exact float they supplied while
    // advance() keeps the clock on exact integers.
    float runSimFrame(int ms, float actual_dt);

public:
    mcrf::Clock runtime;
    std::map<std::string, std::shared_ptr<Timer>> timers;
    // #731 B6: window `id` (0, the main window, is the only one until #732). Throws
    // std::logic_error for an id there is no window for.
    mcrf::EngineWindow& window(mcrf::WindowId id);
    const mcrf::EngineWindow& window(mcrf::WindowId id) const;
    // #732 S5a: the windows in id order. Iterate by index: a callback may open a window.
    size_t windowCount() const { return windows.size(); }
    mcrf::EngineWindow& windowAt(size_t i) { return *windows[i]; }
    // The window showing `scene` (a scene is shown in at most one window, plan Q7), or nullptr.
    mcrf::EngineWindow* windowShowing(const std::string& scene);
    mcrf::EngineWindow* windowShowing(const Scene* scene);
    // The window whose engine overlay holds `d`, or nullptr.
    mcrf::EngineWindow* windowWithOverlayContent(const UIDrawable& d);
    // Window 0, for the whole run (#732: never reassigned). Engine code that is per window
    // takes the window (an EngineWindow&, or the id an event carries); mainWindow() is what is
    // truly the main window's: mcrfpy.window and current_scene, --screenshot, the frame loop's
    // pacing, the profiler, the keyboard and mouse modules (#732 S5a).
    // main window: the window the engine was made with (window 0)
    mcrf::EngineWindow& mainWindow() { return *windows.front(); }
    const mcrf::EngineWindow& mainWindow() const { return *windows.front(); }
    // The main window's current scene's name (mcrfpy.current_scene is mcrfpy.window.scene).
    // main window: mcrfpy.current_scene
    const std::string& sceneName() const { return mainWindow().scene; }
    
    // Profiling metrics (struct defined above class)
    ProfilingMetrics metrics;

    GameEngine();
    GameEngine(const McRogueFaceConfig& cfg);
    ~GameEngine();
    Scene* currentScene();                          // the main window's (current_scene)
    Scene* currentScene(mcrf::EngineWindow& w);     // #732 S5a: `w`'s
    Scene* getScene(const std::string& name);  // #118: Get scene by name
    std::shared_ptr<Scene> getSceneShared(const std::string& name);  // #464: for weak links
    std::vector<std::string> getSceneNames() const;  // #136: Python's scene names, for the explorer
    // The engine's scene before Python activates one (GameEngine.cpp); not one of Python's.
    static constexpr const char* kBootstrapSceneName = "__bootstrap__";
    // #730: the explorer checks it every frame (no allocation). Python's scenes, as
    // getSceneNames(): the bootstrap scene, always registered, is not counted.
    size_t sceneCount() const { return scenes.size() - scenes.count(kBootstrapSceneName); }
    // The main window's scene (mcrfpy.current_scene); #732 S5a: changeScene(w, ...) is `w`'s.
    void changeScene(std::string);
    void changeScene(std::string sceneName, TransitionType transitionType, float duration);
    void changeScene(mcrf::EngineWindow& w, std::string sceneName, TransitionType transitionType,
                     float duration);
    void createScene(std::string);
    void registerScene(const std::string& name, std::shared_ptr<Scene> scene);
    void unregisterScene(const std::string& name);
    // #468: drop every scene, timer and animation (and the Python objects they hold).
    // Part of McRFPy_API::release_python_references(); the engine runs no frame after.
    void releasePythonReferences();
    void quit();
    void setPause(bool);
    // #755: the platform window, or nullptr headless. Window state (title, size, focus,
    // cursor) goes through this, never through getWindow().
    // main window: the profiler, --screenshot and the module-level queries
    mcrf::platform::Window* platformWindow() { return mainWindow().platform.get(); }
    // #755: the context render() draws through. A render outside a frame (a snapshot, a test
    // hook) opens its own pass on it, on its own target.
    // main window: drawing outside a window's frame (3D's helpers, captures by default)
    mcrf::render::RenderContext& renderContext() { return *mainWindow().context; }
    // The size of the main window's render target, whether or not it has been created
    // (EngineWindow::renderSize; automation.size()).
    // main window: mcrfpy.automation's default window
    mcrf::Vector2u renderSize() const { return mainWindow().renderSize(); }
    void run();
    // #557: leave the process the way a top-level sys.exit() does, for the SystemExit a
    // callback raised in the frame that just unwound. Does not return, except in inspect mode.
    // Under `-i` it returns (CPython prints the SystemExit and carries on).
    static void exitForPendingSystemExit();
    void doFrame();  // Single frame update - extracted for Emscripten callback support
    bool isRunning() const { return running; }  // Check if engine should continue running
    void sUserInput();
    // #731 B6: the engine window a platform event happened in (RawEvent::window; 0, said by no
    // window, is the main one), or nullopt for a window the engine does not have.
    std::optional<mcrf::WindowId> windowForEvent(std::uint32_t platform_window_id) const;
    void cleanup(); // Clean up Python references before destruction
    bool executeStartupScripts(); // Execute --exec scripts (called once after final engine setup)
    int getFrame() { return currentFrame; }
    float getFrameTime() { return frameTime; }
    // Note: manageTimer() removed in #173 - use Timer objects directly
    std::shared_ptr<Timer> getTimer(const std::string& name);
    void setWindowScale(float);
    bool isHeadless() const { return headless; }
    // #591: whether the window has keyboard focus, as the focus events last reported it
    // (mcrfpy.window.focused). Headless starts focused.
    // main window: mcrfpy.window's focus
    bool isWindowFocused() const { return mainWindow().input.focused; }
    const McRogueFaceConfig& getConfig() const { return config; }
    void setAutoExitAfterExec(bool enabled) { config.auto_exit_after_exec = enabled; }
    void setExitOnException(bool enabled) { config.exit_on_exception = enabled; }  // #501

    // #730: the one front door for input. Every window event (sUserInput) and every event
    // automation synthesizes comes through here, in this order: noteKeyModifiers (held keys,
    // repeat, modifiers), filterDevInput (dev-tool hotkeys and console focus), noteGameKey
    // (what the game holds), then processEvent (translation into an InputEvent and dispatch)
    // unless a dev tool took the event. A FocusLost first releases every held key (#815,
    // releaseHeldKeys), and the real release of such a key, arriving later, is dropped. A
    // FocusLost, or a KeyReleased the platform made for it (from_focus_loss), first begins the
    // focus loss (#821, beginFocusLoss). injected: an automation event (#601), whose mouse
    // position is already in game coordinates; a real window event's is in window pixels.
    void routeEvent(const mcrf::platform::RawEvent& event, bool injected, mcrf::WindowId window = 0);

    // #730: the input state of a window. One window today (id 0); any other id is a bug.
    mcrf::WindowInput& windowInput(mcrf::WindowId window = 0);
    const mcrf::WindowInput& windowInput(mcrf::WindowId window = 0) const;
    // #730: the engine overlay of a window (src/EngineOverlay.h), looked up like its input
    // state. One window today (id 0); any other id is a bug.
    mcrf::EngineOverlay& overlay(mcrf::WindowId window = 0);

    // #730: the event being dispatched, or null outside a dispatch. Set for the duration of
    // its handlers and restored afterwards, so an event injected from a handler nests. Window
    // events with no InputKind (resize, focus, the pointer leaving) leave it as it was. The one
    // ambient read for code called by user Python with no event argument (TerminalLayer.key).
    const mcrf::InputEvent* currentEvent() const { return current_event; }

    // #601: the pointer in game coordinates, as of the last mouse event (real or injected).
    // What click handlers, automation.position() and mcrfpy.Mouse.pos report.
    // main window: mcrfpy.mouse
    mcrf::Vector2f pointerPosition() const { return mainWindow().input.pointer; }

    // #497: the modifiers carried by the key event handled most recently (mcrfpy.keyboard).
    // They come from the event stream, never from polling the hardware, so synthesized
    // events and queued events agree with what on_key is being told. Cleared on focus loss.
    using KeyModifiers = mcrf::Modifiers;
    // main window: mcrfpy.keyboard
    const KeyModifiers& keyModifiers() const { return mainWindow().input.mods; }
    // #549: true when the key event noted most recently was an auto-repeat (a KeyPressed
    // for a key that is already held). The engine tracks held keys itself, from the event
    // stream, on every backend. routeEvent() updates it once per event, first.
    // main window: mcrfpy.keyboard
    bool keyEventIsRepeat() const { return mainWindow().input.key_event_repeat; }
    // #613: is this key held for the GAME (mcrfpy.keyboard[key] / .pressed)? The key events
    // the game was given decide it: PRESSED/REPEATED set, RELEASED clears, focus loss clears
    // all. A key a developer tool owns (every key while a tool holds the overlay's focus, the
    // console/explorer/profiler hotkeys) is never held for the game; nothing is held while
    // a tool has the keyboard, and the held set is cleared when it takes the keyboard,
    // so a key whose release a tool swallowed is not stuck held afterwards. (keys_held,
    // the raw stream, still drives #549's repeat detection, the dev hotkeys' included.)
    bool isKeyHeld(int code) const;
    // #730 (plan 5): a key event: scene.on_key (property, else the Scene subclass method) first;
    // unless that consumed it (truthy) or changed the current scene, the focused drawable and
    // its ancestors (PyScene::routeFocusChain).
    void routeKey(mcrf::WindowInput& in, const mcrf::InputEvent& ev);
    // #495, #730: a text event, routed as keys are: the engine overlay's focus chain first (D2),
    // then scene.on_text, then the focus chain. A keystroke's text goes only where its key could
    // still have gone: that of a key the overlay consumed goes to the overlay only; that of a key
    // scene.on_key consumed (WindowInput::scene_took_keystroke) to scene.on_text only.
    void dispatchText(mcrf::WindowInput& in, const mcrf::InputEvent& ev);
    // #730 (D2): a key event, before the scene sees it. A PRESSED goes to the engine overlay's
    // focus chain; consumed (truthy, or a raise), the key is the overlay's until its RELEASED
    // (WindowInput::overlay_keys) and this returns true. The REPEATED and RELEASED of such a key
    // go to the overlay only (true); those of any other key are the game's (false). While a
    // developer tool holds the overlay's focus (D3), every key event is the overlay's, the
    // REPEATED of a game key included, except the RELEASED of a key whose PRESSED the game had:
    // that is the game's (a game key stays the game's). True also when an exit is pending.
    bool routeOverlayKey(mcrf::WindowInput& in, const mcrf::InputEvent& ev);

    // #590: mouse capture (the state is WindowInput::capture; routeButton dispatches). One
    // pointer, one capture per window, whatever scene is current.
    // The holder, or null when there is no capture or its holder no longer exists: the main
    // window's, or (#732 S5a) that of the window whose input `in` is.
    std::shared_ptr<UIDrawable> mouseCaptureHolder();
    std::shared_ptr<UIDrawable> mouseCaptureHolder(mcrf::WindowInput& in);
    // #730: the holder as Python may see it (mcrfpy.mouse.capture): null also when the engine
    // overlay holds the capture, since no overlay drawable is ever handed to Python.
    std::shared_ptr<UIDrawable> userMouseCaptureHolder();
    // A release the window never received: deliver to the holder the release of each captured
    // button in `mask`, at the last known pointer position, and end its share of the capture.
    // Run on a new press of a captured button and on focus loss (processEvent). False when a
    // callback asked to exit (#557), so the caller stops. Of the window whose input `in` is.
    bool releaseCapturedButtons(mcrf::WindowInput& in, unsigned mask);
    // #730 (plan 4.4, 4.5; review S9): the current scene of `w` is about to stop being current
    // (called where `scene` changes, while the old scene is still current). Every drawable it
    // hovers gets its exit, at the last pointer position, then the capture's holder, if it is
    // the scene's, the release of each button it holds, then its focused drawable gets
    // on_unfocus (the scene keeps it, PyScene::suspendFocus). The engine overlay's hover,
    // capture and focus are untouched. The next motion enters the new scene's drawables.
    void leaveSceneInput(mcrf::EngineWindow& w);
    // #730 (plan 5): a scene has just become current in `w` (after its on_enter): its
    // remembered focus, if still focusable, gets on_focus again.
    void enterSceneInput(mcrf::EngineWindow& w);

    // #730: the developer tools (console, editor, explorer) of a window, on its engine overlay
    // (src/devtools/DevTools.h). One window today (id 0).
    mcrf::DevTools& devTools(mcrf::WindowId window = 0);
    // #730 (decision D1): mcrfpy.set_dev_console(). Never set: on with a window (desktop, web),
    // off under --headless. Disabling hides every tool and drops the focus one held; the
    // hotkeys then reach the game.
    bool devToolsEnabled() const { return dev_tools_enabled.value_or(!headless); }
    void setDevToolsEnabled(bool on);
    // #613, #730: a developer tool holds the overlay's focus, so it owns the keyboard.
    // The main window's tools (mcrfpy.keyboard); #732 S5a: the overload is window `id`'s.
    bool devToolsOwnKeyboard() const;
    bool devToolsOwnKeyboard(mcrf::WindowId id) const;

    // #496: the keys that toggle the developer overlays (console, scene explorer, profiler overlay).
    // Unknown means "no hotkey". Defaults are Grave and F4; a game that needs every key
    // (a terminal, a text editor) sets them to Unknown, or moves them.
    mcrf::Key getConsoleKey() const { return console_key; }
    mcrf::Key getExplorerKey() const { return explorer_key; }
    void setConsoleKey(mcrf::Key k) { console_key = k; }
    void setExplorerKey(mcrf::Key k) { explorer_key = k; }
    // #503: the profiler overlay's hotkey (default F3), same rules.
    mcrf::Key getProfilerKey() const { return profiler_key; }
    void setProfilerKey(mcrf::Key k) { profiler_key = k; }

private:
    // The steps of routeEvent(), each run exactly once per event, in this order.
    // #497/#549: held keys, repeat and modifiers; before any filtering, so a key a dev tool
    // swallows still updates them.
    void noteKeyModifiers(mcrf::WindowInput& in, const mcrf::platform::RawEvent& event);
    // The one place developer-tool input is intercepted. True when `event` belongs to a dev
    // tool's hotkey and must not reach the game; injected events are treated like real ones
    // (#496). Keys for a focused tool are not taken here: they reach it through the engine
    // overlay (routeOverlayKey). The console and explorer hotkeys are inert while the tools are
    // disabled (devToolsEnabled(): headless by default, or mcrfpy.set_dev_console(False)); the
    // profiler's wherever there is no window.
    bool filterDevInput(mcrf::WindowInput& in, const mcrf::platform::RawEvent& event);
    // #613: a key event's effect on the game's held keys; `reached_game` is false when
    // filterDevInput() took it.
    void noteGameKey(mcrf::WindowInput& in, const mcrf::platform::RawEvent& event, bool reached_game);
    // #815: on focus loss, a RELEASED for every key still held, each through routeEvent as a
    // real release (so to the owner its PRESSED found): non-modifier keys first, then the
    // modifiers; in rounds until nothing is held (a release's callback may press a key), at
    // most 16 (then a RuntimeError through print_callback_error). False when a callback asked
    // to exit (#557/#569): the rest are not delivered.
    bool releaseHeldKeys(mcrf::WindowInput& in, bool injected);
    // Translate into an InputEvent and dispatch it.
    void processEvent(mcrf::WindowInput& in, const mcrf::platform::RawEvent& event, bool injected);

    // #730 (plan 3): pointer routing over the window's ordered roots, [overlay, current scene].
    // The roots, topmost first: the engine overlay's, then the current scene's (if it is a
    // PyScene).
    std::vector<mcrf::InputRoot> inputStack(mcrf::EngineWindow& w);
    // A button event: to the capture's holder (#590), whichever root it is under; else to the
    // engine overlay if its Click hit path is non-empty (an unconsumed event stops there, as at
    // any root); else to the scene (PyScene::routeButton). A press checks the overlay's focus.
    void routeButton(mcrf::WindowInput& in, const mcrf::InputEvent& ev);
    // A wheel event: the overlay's Scroll hit path if non-empty, else the scene's.
    void routeScroll(mcrf::WindowInput& in, const mcrf::InputEvent& ev);
    // #590: a button event for the capture's holder, wherever the pointer is: delivered with the
    // holder as target, in its root's space (`window_space` for a holder no longer under any
    // root), `over` when a click here would reach the holder itself.
    void deliverCaptured(UIDrawable& holder, const mcrf::InputEvent& ev, bool window_space);
    // #730 (plan 4.4): a pointer motion. The hover hit path is the overlay's if non-empty, else
    // the scene's; the passive sets follow it (overlay's, then the scene's). Diffed against
    // the window's hover state (hoverDiff).
    void routeHover(mcrf::WindowInput& in, const mcrf::InputEvent& ev);
    // The hover hit-test and diff of routeHover at `ev`; `moves`: a motion (MouseMove to every
    // hovered drawable and the capture's holder).
    void hoverAt(mcrf::WindowInput& in, const mcrf::InputEvent& ev, bool moves);
    // #730: once per frame (doFrame, runSimFrame), before the timers: if the engine overlay's
    // content changed under a still pointer (EngineOverlay::takeHoverDirty) and the pointer is
    // in the window, re-run the hover diff at its last position, without moves.
    void refreshOverlayHover(mcrf::EngineWindow& w);
    // The pointer is over nothing: the window lost it (#363) or its focus (#367). The same
    // diff, against nothing; exits report `pos` / `pixel`.
    void clearHover(mcrf::WindowInput& in, mcrf::Vector2f pos, mcrf::Vector2f pixel);
    // The current scene stops being current: its drawables leave the hover state (with their
    // exits); the overlay's keep theirs. At the last pointer position.
    void clearSceneHover(mcrf::WindowInput& in);
    // One hovered drawable of a new hover state: its depth (ancestors above it) and whether it
    // is under the engine overlay.
    struct HoverNow { std::shared_ptr<UIDrawable> node; unsigned depth; bool window_space; };
    // The hover diff: the new state (`now`) and every `hovered` bit are committed first, then the
    // drawables that left get MouseExit (deepest first), those that came get MouseEnter
    // (outermost first), and, for a motion (`moves`), every hovered drawable gets MouseMove,
    // and the capture's holder (#590) its MouseMove once, wherever the pointer is. A drawable
    // gets a kind only if it handles or tracks it; each in its root's space. `target`: the
    // deepest node of the hover hit path.
    void hoverDiff(mcrf::WindowInput& in, const mcrf::InputEvent& ev, std::vector<HoverNow> now,
                   UIDrawable* target, bool moves);

    std::optional<bool> dev_tools_enabled;           // #730 (D1): see devToolsEnabled()
    const mcrf::InputEvent* current_event = nullptr; // #730: see currentEvent()
    // Sets current_event for one dispatch and restores the outer one (an injected event nests).
    struct EventScope {
        GameEngine& g;
        const mcrf::InputEvent* saved;
        EventScope(GameEngine& engine, const mcrf::InputEvent& ev) : g(engine), saved(engine.current_event) { g.current_event = &ev; }
        ~EventScope() { g.current_event = saved; }
        EventScope(const EventScope&) = delete;
        EventScope& operator=(const EventScope&) = delete;
    };
    // #591: a GainedFocus/LostFocus reached processEvent. On a change, record it and run
    // window.on_focus / on_unfocus; an event that changes nothing calls nothing.
    void noteFocus(mcrf::EngineWindow& w, bool gained);
    // #821: a focus loss has begun: window.focused reads False from here on, so every release
    // the loss causes (the platform's key-ups ahead of the FocusLost, releaseHeldKeys, the
    // capture's releases) is delivered unfocused; on_unfocus stays owed until noteFocus(false).
    void beginFocusLoss(mcrf::EngineWindow& w);
    mcrf::Key console_key = mcrf::Key::Grave;
    mcrf::Key explorer_key = mcrf::Key::F4;
    mcrf::Key profiler_key = mcrf::Key::F3;
public:
    
    // Window property accessors: the main window's (mcrfpy.window, whose properties still read
    // window 0); #732 S5a: the overloads taking an EngineWindow& are that window's. vsync and
    // framerate_limit are the frame loop's, set on the main window.
    // main window: mcrfpy.window's accessors (other windows take an EngineWindow&)
    const std::string& getWindowTitle() const { return mainWindow().title; }
    void setWindowTitle(const std::string& title) { setWindowTitle(mainWindow(), title); }
    void setWindowTitle(mcrf::EngineWindow& w, const std::string& title);
    bool getVSync() const { return mainWindow().vsync; }
    void setVSync(bool enabled);
    unsigned int getFramerateLimit() const { return mainWindow().framerate_limit; }
    void setFramerateLimit(unsigned int limit);

    // Viewport system (the view itself is EngineWindow::gameViewFor; ViewMapping.h maps it)
    void setGameResolution(unsigned int width, unsigned int height) { setGameResolution(mainWindow(), width, height); }
    void setGameResolution(mcrf::EngineWindow& w, unsigned int width, unsigned int height);
    mcrf::Vector2u getGameResolution() const { return mainWindow().game_resolution; }
    void setViewportMode(ViewportMode mode) { setViewportMode(mainWindow(), mode); }
    void setViewportMode(mcrf::EngineWindow& w, ViewportMode mode);
    ViewportMode getViewportMode() const { return mainWindow().viewport_mode; }
    std::string getViewportModeString() const;
    // #755 S5: run `work` on the render device's thread, with the GIL, and return its result.
    // On the device thread it runs at once. On another thread that holds mcrfpy.lock() while
    // the device thread waits in the lock's window, the device thread runs it and the caller
    // waits; a Python exception `work` set (it returns false) is raised in the caller, and a
    // C++ exception it threw is rethrown there. Any other thread: RuntimeError (naming
    // `what`), false. Device calls are made on the device thread only (render/Texture.h).
    bool runOnDeviceThread(const char* what, const std::function<bool()>& work);

    // #153 - Headless simulation control
    float step(float dt = -1.0f);  // Advance simulation ONE frame; dt<0 means advance to next event
    // #396 - Advance the simulation clock by exactly `ms` milliseconds, running one
    // simulation frame per timer-interval boundary crossed so no repeating timer skips
    // an interval. Returns the milliseconds actually advanced (0 in windowed mode).
    int advance(int ms);
    int getSimulationTime() const { return simulation_time; }
    // #839 - The simulation clock read this moment. simulation_time stands still during a frame,
    // and the next frame's dt includes all of this one; whatever starts mid-frame and is measured
    // against later frames (a timer's epoch) starts here, not at the frame's beginning. Headless it
    // is simulation_time: only step()/advance() are time.
    int liveSimulationTime() const;
    // Render the current state (the scene, or a transition) into `target` (null: the
    // backbuffer) in `view`; zero simulation time. Device thread only.
    // #732 S5a: `w`'s scene, through `w`'s context.
    void renderScene(mcrf::EngineWindow& w, const mcrf::render::Target* target,
                     const mcrf::render::View& view);
    // #568: THE capture every screenshot goes through. Draw, then capture: renders the
    // current state on demand into an offscreen target (headless: the device's offscreen
    // backbuffer; windowed: the window's capture_target, never the window) and reads it back into `out`
    // (#755: RenderDevice::read), synchronously, on the device thread (runOnDeviceThread: a
    // lock holder's capture is drawn by the main thread while the holder waits),
    // wherever it is called -- inside a callback or outside, headless or windowed. A capture
    // inside a callback therefore includes that callback's changes so far. No simulation time
    // passes and the window is not touched. Overlays (profiler, the engine
    // overlay of #730 and the developer tools on it) are not drawn; `with_overlay` (the
    // window_image test hook) draws the engine overlay over it as a second pass, as doFrame.
    // Returns false with a Python RuntimeError set if called while a render pass is running
    // (a warnings hook during a draw), when the device cannot read, or from a thread that is
    // neither the main thread nor a mcrfpy.lock() holder it is waiting for. Throws
    // mcrf::NoDisplayError without a display.
    // The main window's (automation.screenshot() without window=, --screenshot); #732 S5a: the
    // overload is `w`'s, drawn through its context into its capture target, in its view.
    // #732 S2: a transparent window's frame is premultiplied RGBA; the capture is converted to
    // straight alpha (Image::unpremultiply), what an image file holds, unless `premultiplied`
    // (the window_pixels test hook: the frame's own bytes). An opaque window's has alpha 255
    // everywhere and is returned as read.
    // main window: automation.screenshot() / --screenshot default
    bool captureFrame(mcrf::Image& out, bool with_overlay = false) { return captureFrame(mainWindow(), out, with_overlay); }
    bool captureFrame(mcrf::EngineWindow& w, mcrf::Image& out, bool with_overlay = false,
                      bool premultiplied = false);
    // #584: `--screenshot [path]`. Called instead of run() once the startup script(s) have
    // set the scene up: captures it with captureFrame() (no frame runs) and saves it to the
    // configured path (default screenshot.png). Returns the process exit status: 0 if the
    // file was written, 1 if not (the reason printed to stderr). A callback error during the
    // draw (a Viewport3D that cannot render, say) fails the run as #569 makes it, and the
    // file is NOT written: the image would not show the scene. In continue mode
    // (--continue-after-exceptions) the error is printed and the file is written.
    int saveStartupScreenshot();

    // #219 - Thread synchronization for background threads
    FrameLock& getFrameLock() { return frameLock; }
    // #556: the exiting main thread's hook, before it joins other threads. Closes the frame
    // lock now, or -- when another live thread still drives the clock -- when that thread ends.
    void closeFrameLockForShutdown();
    // True while doFrame()/runSimFrame() runs: timers and callbacks execute in it, and a
    // frame cannot be re-entered (#551).
    bool inFrame() const { return in_frame; }
    bool isMainThread() const { return std::this_thread::get_id() == main_thread_id; }

    // #411 - Exactly one thread drives the simulation clock. The first thread to run a
    // frame claims it: the main thread when run() starts the engine's own loop, otherwise
    // the first caller of step()/advance(). Ownership passes on only when the owning
    // thread exits. claimClock() returns false (and claims nothing) when another live
    // thread owns it. ownsClock() is what mcrfpy.lock() asks: the owner never waits on
    // the barrier its own frames open, and before anyone owns the clock the main thread
    // is treated as the owner, as it always was.
    bool claimClock();
    bool ownsClock() const;

    std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>> scene_ui(std::string scene);

};

/**
 * @brief Visual overlay that displays real-time profiling metrics
 */
class GameEngine::ProfilerOverlay {
private:
    std::shared_ptr<mcrf::render::text::Font> font;
    mcrf::render::text::TextLayout text;   // #755 S7
    mcrf::render::RectShape background;   // #755 S3
    bool visible;
    int updateInterval;
    int frameCounter;

    mcrf::Color getPerformanceColor(float frameTimeMs);
    std::string formatFloat(float value, int precision = 1);
    std::string formatPercentage(float part, float total);

public:
    explicit ProfilerOverlay(std::shared_ptr<mcrf::render::text::Font> font);
    void toggle();
    void setVisible(bool vis);
    bool isVisible() const;
    // toggleKey: name of the hotkey that hides the overlay, or nullptr when none is bound.
    void update(const ProfilingMetrics& metrics, const char* toggleKey);
    void render(mcrf::render::RenderContext& ctx);
};
