#pragma once
#include "Common.h"
#include "Python.h"
#include <list>
#include <atomic>
#include <filesystem>

#include "PyFont.h"
#include "PyTexture.h"
#include "McRogueFaceConfig.h"
#include "InputEvent.h"

class GameEngine; // forward declared (circular members)

class McRFPy_API
{
private:
    static const int texture_size = 16, // w & h (pixels) of one sprite in the tex
        texture_width = 12, texture_height = 11, // w & h sprite/frame count
        texture_sprite_count = 11 * 12; // t_width * t_height, minus blanks?

    McRFPy_API();


public:
    static PyObject* mcrf_module;
    static std::shared_ptr<PyFont> default_font;
    static std::shared_ptr<PyTexture> default_texture;
    // The engine font, McRogueFace Mono (#600), relative to the engine's directory (#648).
    static constexpr const char* ENGINE_FONT = "assets/McRogueFaceMono-Regular.ttf";
    // Its full path: executableDirectory() / ENGINE_FONT, whatever the working directory.
    static std::filesystem::path engineFontPath();
    // mcrfpy.default_font: the engine font unless a script assigned another, loaded on first
    // use (#451). nullptr if the engine font can't be loaded; the failure is not cached, so the
    // next use tries again (#648). Sets no Python error: engine code calls it before Python runs.
    static std::shared_ptr<PyFont> defaultFont();
    // defaultFont() for Python callers: nullptr with OSError set, naming the path (#648).
    static std::shared_ptr<PyFont> defaultFontOrRaise();
    // The default texture, loaded on first use (#451). nullptr with RuntimeError set when
    // there is no display to create it on.
    static std::shared_ptr<PyTexture> defaultTexture();
    // mcrfpy.TextureWarning (a UserWarning): developer education about which texture
    // a grid draws with (#453, #454). Switched off with the warnings module.
    static PyObject* texture_warning;
    // mcrfpy.RenderWarning (a UserWarning, #812): a setting that cannot show in the drawn frame.
    static PyObject* render_warning;
    //inline static sf::Sprite sprite;
    //inline static sf::Texture texture;
    //static void setSpriteTexture(int);
    inline static GameEngine* game;
    // Game path (no script/command): the config carries the interpreter flags (#505).
    static void api_init_game(const McRogueFaceConfig& config);
    static void api_init(const McRogueFaceConfig& config);
    static PyStatus init_python_with_config(const McRogueFaceConfig& config);
    static void api_shutdown();
    // #468: release every Python reference the engine holds -- scenes and their trees,
    // the scene registry, timers, animations, audio, the default font/texture, the
    // enum classes and other module statics -- while the interpreter is still whole.
    // Runs once, as the first-registered (so last-run) atexit callback, which every
    // exit path reaches: api_shutdown()'s Py_Finalize, and sys.exit(), which finalizes
    // inside PyErr_Print() without returning to main(). Finalization runs it after
    // joining non-daemon threads and before it clears anything. The engine runs no
    // frame afterwards.
    static void release_python_references();
    // Python API functionality - use mcrfpy.* in scripts
    //static PyObject* _drawSprite(PyObject*, PyObject*);
    static void REPL_device(FILE * fp, const char *filename);
    static void REPL();

    // Internal - used by PySceneClass_get_children()
    static PyObject* _sceneUI(PyObject*, PyObject*);

    // Internal - used by PySceneObject::activate()
    static PyObject* _setScene(PyObject*, PyObject*);

    // Note: setTimer/delTimer removed in #173 - use Timer objects instead

    // #153 - Headless simulation control
    static PyObject* _step(PyObject*, PyObject*);
    static PyObject* _advance(PyObject*, PyObject*);

    static PyObject* _exit(PyObject*, PyObject*);
    static PyObject* _setScale(PyObject*, PyObject*);

    // accept keyboard input from scene
    static mcrf::Vector2i cursor_position;
    

    // The script's directory is sys.path[0] while it runs (setScriptDir). main_script: this
    // is the program (game.py), so its directory takes <exe dir>/scripts' place (#452);
    // otherwise (an --exec script, #709) it is put in front of what is there.
    // False if the run must not go on: the script could not be loaded (loadScriptFile has
    // printed why), or it raised and that failed the run (#581: traceback printed, exit
    // status 1 latched by signalCallbackException()). A script that raised returns true
    // only where an exception does not fail the run (--continue-after-exceptions, -i).
    static bool executeScript(std::string, bool main_script = false);
    // The directory of the running engine binary (symlinks resolved). The engine's own
    // resources (the engine font, mcrfpy.default_font) are found here, whatever the working directory.
    static std::filesystem::path executableDirectory();
    // Reads the script to run, as `python3 <path>` would (#580): a file, or a directory's
    // __main__.py. On success `path` names the file read and `from_directory` says it came
    // from a directory (whose directory then belongs at sys.path[0]). On failure prints
    // the error to stderr in CPython's wording ("can't open file ...", "can't find
    // '__main__' module in ...") and returns false. Never throws.
    static bool loadScriptFile(std::string& path, std::string& source, bool& from_directory);
    // THE place a script's directory goes onto sys.path: sys.path[0] is the directory of
    // the script about to run (for a directory, the directory itself), the way
    // `python dir/script.py` does. main_script (#452): the directory replaces the
    // <exe dir>/scripts entry. Otherwise (--exec, #709) it is inserted in front and nothing
    // is removed: earlier --exec scripts' directories stay, for the callbacks they left
    // behind, and so does the engine's scripts/. Returns -1 with an exception set on failure.
    static int setScriptDir(const std::string& script_path, bool main_script);
    // Runs a script's source in __main__ with its real path as the code's filename (#422),
    // so tracebacks, linecache and profilers name the file. Same result and error handling
    // as PyRun_SimpleString: 0 on success, -1 after printing the error.
    static int runScriptSource(const std::string& source, const std::string& path);
    static void executePyString(std::string);
    
    // Helper to mark scenes as needing z_index resort
    static void markSceneNeedsSort();
    
    // Name-based finding methods
    static PyObject* _find(PyObject*, PyObject*);
    static PyObject* _findAll(PyObject*, PyObject*);
    
    // Profiling/metrics
    static PyObject* _getMetrics(PyObject*, PyObject*);

    // Engine-internal RNG seeding (#394)
    static PyObject* _setRandomSeed(PyObject*, PyObject*);
    static PyObject* _getRandomSeed(PyObject*, PyObject*);

    // Benchmark logging (#104)
    static PyObject* _startBenchmark(PyObject*, PyObject*);
    static PyObject* _endBenchmark(PyObject*, PyObject*);
    static PyObject* _logBenchmark(PyObject*, PyObject*);

    // Developer console
    static PyObject* _setDevConsole(PyObject*, PyObject*);

    // #215: Bresenham line algorithm (replaces mcrfpy.libtcod.line)
    static PyObject* _bresenham(PyObject*, PyObject*, PyObject*);

    // Scene lifecycle management for Python Scene objects
    static void triggerSceneChange(const std::string& from_scene, const std::string& to_scene);
    // #732 S5a: each names the scene (a window's): update(dt), on_resize, and the subclass
    // on_key / on_text method, whose result is returned (#730: truthy consumes).
    static void updatePythonScene(const std::string& scene, float dt);
    static void triggerResize(const std::string& scene, mcrf::Vector2u new_size);
    static mcrf::InputResult triggerKeyEvent(const std::string& scene, const mcrf::InputEvent& ev);
    static mcrf::InputResult triggerTextEvent(const std::string& scene, const std::string& utf8);  // #495

    // #151: Module-level scene property accessors
    static PyObject* api_get_scenes();

    // #173: Module-level timer collection accessor
    static PyObject* api_get_timers();

    // Module-level animation collection accessor
    static PyObject* api_get_animations();

    // Exception handling - signal game loop to exit on unhandled Python exceptions
    static std::atomic<bool> exception_occurred;
    static std::atomic<int> exit_code;

    // #557/#569: an exception raised by a callback inside a frame -- a SystemExit, or any
    // other while config.exit_on_exception is set -- is recorded here instead of being
    // printed (or finalizing the interpreter under the frame). The frame code stops
    // dispatching callbacks (exitPending()), unwinds, and the exception surfaces at the
    // top: step()/advance() re-raise the original exception into the script; the windowed
    // loop prints it and exits (SystemExit: its code; anything else: 1). GIL-protected.
    // `what` names the callback kind for a PEP 678 note (nullptr: no note).
    // The developer console never ends the run (#730): while mcrf::PyExec runs on the calling
    // thread, a non-exit exception is kept for the console (exit_on_exception or not; printed into
    // the console instead when another is already pending), and signalCallbackException() latches
    // nothing. A dispatcher that re-raises hands it to the console's code; the rest wait for
    // takeConsoleCallbackError() at the end of the run. A SystemExit is unchanged (#557).
    static bool deferCallbackError(const char* what);  // true if the pending error was taken
    // The pending exception if it was kept for the console run (a new reference, cleared), else
    // nullptr. Called by PyExec::run when its code returns.
    static PyObject* takeConsoleCallbackError();
    static bool exitPending();
    static bool pendingIsSystemExit();
    static void raisePendingExit();  // sets the recorded exception as the current error
    // For a binding that dispatches callbacks synchronously for its Python caller
    // (Grid.step(), Scene.activate(), the current_scene setter, the Scene constructor, the
    // automation.* event injectors): call it FIRST (an exit already requested is raised before
    // the binding does anything) and again before returning (one the dispatch asked for comes
    // out of the call into the caller's own code like any raise). If it returns true, set the
    // error and the binding returns NULL / -1. On a thread that does not own the clock it
    // returns false and the exit stays pending for the owner.
    static bool propagatePendingExit();
    // #556: keep the frame-lock close hook the first threading-atexit hook to run. Called by
    // a thread about to wait in mcrfpy.lock(), because later registrations (a
    // ThreadPoolExecutor's) land after ours and would run before it. 0, or -1 with an error set.
    static int keepShutdownHookFirst();

    static void signalPythonException();  // Called by exception handlers
    // A callback exception was printed, not raised (outside a frame): exit status 1 unless
    // continue mode (exit_on_exception False) or -i.
    static void signalCallbackException();
    static bool shouldExit();             // Checked by game loop
};
