#include "Display.h"
#include "Common.h"
#include "PyWrap.h"
#include "GameEngine.h"
#include "CommandLineParser.h"
#include "McRogueFaceConfig.h"
#include "McRFPy_API.h"
#include "PyFont.h"
#include "PyTexture.h"
#include "Animation.h"
#include "Timer.h"
#include "render/RenderDevice.h"   // DeviceError
#include "render/DeviceFactory.h"  // #732 S1: --capabilities
#include "render/Texture.h"        // setCurrentDevice
#include "Capabilities.h"
#include "Audio.h"
#include <Python.h>
#include <iostream>
#include <fstream>
#include <filesystem>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

// Forward declarations
int run_game_engine(const McRogueFaceConfig& config);
int run_python_interpreter(const McRogueFaceConfig& config);

#ifdef _WIN32
// #605: main()'s argv is in the legacy (ANSI) code page, but arguments go to Python as bytes
// decoded as UTF-8 (#603). Read them as UTF-16 and convert to UTF-8 here, at the entry point.
// An argument that is not valid UTF-16 (a lone surrogate) is an error, not replaced.
// CommandLineToArgvW splits as msvcrt's parser does (they differ only on `""` inside quotes).
static bool utf8_arguments(std::vector<std::string>& out)
{
    int n = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &n);
    if (!wargv) return false;
    bool ok = true;
    for (int i = 0; i < n && ok; i++) {
        int len = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wargv[i], -1,
                                      nullptr, 0, nullptr, nullptr);
        if (len <= 0) { ok = false; break; }
        std::string arg(static_cast<size_t>(len), '\0');
        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wargv[i], -1,
                                arg.data(), len, nullptr, nullptr) != len) { ok = false; break; }
        arg.resize(static_cast<size_t>(len) - 1);  // drop the terminator
        out.push_back(std::move(arg));
    }
    LocalFree(wargv);
    return ok;
}
#endif

// #732 S1: --capabilities. No engine and no window: the window rows are asked of the platform as
// a windowed run would ask them, and the render device is made (on its hidden carrier window,
// when there is a display) so that what draws can be named.
static int print_capabilities(const McRogueFaceConfig& config)
{
    mcrf::audio::configure(config.audio_enabled);
    std::unique_ptr<mcrf::render::RenderDevice> device = mcrf::render::createDevice();
    mcrf::render::setCurrentDevice(device.get());
    const mcrf::render::SurfaceId surface = device->createSurface(nullptr, mcrf::Vector2u(1, 1));
    std::cout << mcrf::capabilities::report() << std::flush;
    device->destroySurface(surface);
    mcrf::render::setCurrentDevice(nullptr);
    device.reset();
    return 0;
}

int main(int argc, char* argv[])
{
#ifdef _WIN32
    std::vector<std::string> utf8_args;
    if (!utf8_arguments(utf8_args)) {
        std::cerr << "mcrogueface: the command line could not be converted to UTF-8 "
                     "(an argument is not valid UTF-16)" << std::endl;
        return 1;
    }
    std::vector<char*> utf8_argv;
    for (auto& a : utf8_args) utf8_argv.push_back(a.data());
    utf8_argv.push_back(nullptr);
    argc = static_cast<int>(utf8_args.size());
    argv = utf8_argv.data();
#endif
    McRogueFaceConfig config;
    CommandLineParser parser(argc, argv);

    auto parse_result = parser.parse(config);
    if (parse_result.should_exit) {
        return parse_result.exit_code;
    }

    if (config.print_capabilities) {
        try {
            return print_capabilities(config);
        } catch (const std::exception& e) {
            std::cerr << "mcrogueface: --capabilities: " << e.what() << std::endl;
            return 1;
        }
    }

    // Special handling for -m module: let Python handle modules properly
    if (!config.python_module.empty()) {
        config.python_mode = true;
    }

    // Initialize based on configuration
    try {
        if (config.python_mode) {
            return run_python_interpreter(config);
        } else {
            return run_game_engine(config);
        }
    } catch (const mcrf::NoDisplayError& e) {
        // #451: the engine needed a display outside any Python call (a headless frame
        // loop rendering, say). Python entry points raise RuntimeError instead.
        std::cerr << "mcrogueface: " << e.what() << std::endl;
        return 1;
    } catch (const mcrf::render::DeviceError& e) {
        // #755 S12: the device could not render outside any Python call (the null backend's
        // frame loop: --headless --run-forever draws every frame). Python entry points raise.
        std::cerr << "mcrogueface: " << e.what() << std::endl;
        return 1;
    }
}

int run_game_engine(const McRogueFaceConfig& config)
{
#ifdef __EMSCRIPTEN__
    // The browser's main loop outlives main(): GameEngine::run() hands the engine to
    // emscripten_set_main_loop_arg(..., simulate_infinite_loop=1), which leaves main() by
    // throwing, and every later frame calls back into it. A GameEngine on this function's stack
    // would be freed by then: with C++ exceptions compiled in (#769), each frame of the unwind
    // restores the stack pointer and the next calls overwrite it. The page owns the engine for
    // its whole life, so it is never deleted (the loop calls cleanup() when the game quits).
    GameEngine& g = *new GameEngine(config);
#else
    GameEngine g(config);
#endif
    // #584: --screenshot draws what scripts/game.py set up, saves it and exits; no frames.
    // (A game.py that raised has failed the run already, #581: run() exits 1 at once.)
    if (config.take_screenshot && !McRFPy_API::shouldExit()) {
        int code = g.saveStartupScreenshot();
        McRFPy_API::api_shutdown();
        return code;
    }
    g.run();
    if (Py_IsInitialized()) {
        McRFPy_API::api_shutdown();
    }

    // Return exception exit code if a Python exception signaled exit
    if (McRFPy_API::shouldExit()) {
        return McRFPy_API::exit_code.load();
    }
    return 0;
}

// #677: a headless script's top level has returned to the engine. Nothing on the main
// thread can call step() any more (headless, it is the only clock), so the run ends as
// `python script.py` does: non-daemon threads are waited for (they may drive step(), #411);
// otherwise timers or animations left active can never run, which fails the run (#350's
// false pass: a test that set up timers and fell off the end). Returns the exit status;
// the engine and the interpreter are shut down.

// Live non-daemon threads other than the main thread, which CPython's finalization joins.
// Threads exist only if `threading` was imported. -1 with an exception set on error.
static int live_non_daemon_threads()
{
    mcrf::PyRef name(PyUnicode_FromString("threading"));
    if (!name) return -1;
    mcrf::PyRef threading(PyImport_GetModule(name.get()));
    if (!threading) return PyErr_Occurred() ? -1 : 0;
    mcrf::PyRef threads(PyObject_CallMethod(threading.get(), "enumerate", NULL));
    if (!threads) return -1;
    mcrf::PyRef main_thread(PyObject_CallMethod(threading.get(), "main_thread", NULL));
    if (!main_thread) return -1;
    mcrf::PyRef seq(PySequence_Fast(threads.get(), "threading.enumerate() is not a sequence"));
    if (!seq) return -1;
    int count = 0;
    for (Py_ssize_t i = 0; i < PySequence_Fast_GET_SIZE(seq.get()); i++) {
        PyObject* t = PySequence_Fast_GET_ITEM(seq.get(), i);  // borrowed; seq holds it
        if (t == main_thread.get()) continue;
        mcrf::PyRef daemon(PyObject_GetAttrString(t, "daemon"));
        if (!daemon) return -1;
        int is_daemon = PyObject_IsTrue(daemon.get());
        if (is_daemon < 0) return -1;
        if (is_daemon) continue;
        mcrf::PyRef alive(PyObject_CallMethod(t, "is_alive", NULL));
        if (!alive) return -1;
        int is_alive = PyObject_IsTrue(alive.get());
        if (is_alive < 0) return -1;
        if (is_alive) count++;
    }
    return count;
}

// "timer 'a', 2 animations ('x', 'opacity')", or "" when nothing can fire.
static std::string describe_pending_work(const GameEngine& engine)
{
    std::vector<std::string> timer_names;
    for (const auto& [name, timer] : engine.timers) {
        if (timer && timer->isActive()) timer_names.push_back("'" + name + "'");
    }
    std::vector<std::string> properties;
    for (const auto& anim : AnimationManager::getInstance().getActiveAnimations()) {
        if (anim && !anim->isComplete() && anim->hasValidTarget())
            properties.push_back("'" + anim->getTargetProperty() + "'");
    }
    // #797: a running chain or group keeps the run going too
    const size_t sequences = AnimationManager::getInstance().runningSequences().size();
    auto join = [](const std::vector<std::string>& v) {
        std::string s;
        for (size_t i = 0; i < v.size(); i++) s += (i ? ", " : "") + v[i];
        return s;
    };
    std::string out;
    if (!timer_names.empty())
        out += (timer_names.size() == 1 ? "timer " : "timers ") + join(timer_names);
    if (!properties.empty()) {
        if (!out.empty()) out += " and ";
        out += std::to_string(properties.size()) +
               (properties.size() == 1 ? " animation (" : " animations (") + join(properties) + ")";
    }
    if (sequences) {
        if (!out.empty()) out += " and ";
        out += std::to_string(sequences) +
               (sequences == 1 ? " animation chain or group" : " animation chains or groups");
    }
    return out;
}

static int end_headless_run(GameEngine* engine, const std::string& what)
{
    int threads = live_non_daemon_threads();
    if (threads < 0) {
        PyErr_Print();
        McRFPy_API::api_shutdown();
        delete engine;
        return 1;
    }
    if (threads == 0) {
        std::string pending = describe_pending_work(*engine);
        if (!pending.empty()) {
            std::cerr << "mcrogueface: " << what << " finished without calling sys.exit(), "
                      << "leaving " << pending << " pending.\n"
                      << "  In headless mode the engine cannot advance time on its own: "
                      << "mcrfpy.step() is the clock, so these can never run.\n"
                      << "  Call mcrfpy.step() until they are done, end the script with "
                      << "sys.exit(), or pass --run-forever to keep the process alive.\n";
            McRFPy_API::api_shutdown();
            delete engine;
            return 1;
        }
    }
    // Nothing pending, or threads still running: Py_Finalize joins them, after #556's hook
    // has closed the frame lock to threads that would wait on a clock nobody drives.
    McRFPy_API::api_shutdown();
    delete engine;
    return McRFPy_API::shouldExit() ? McRFPy_API::exit_code.load() : 0;
}

int run_python_interpreter(const McRogueFaceConfig& config)
{
    // Create a game engine with the requested configuration
    GameEngine* engine = new GameEngine(config);

    // Initialize Python with configuration (argv is constructed from config).
    // #603: a failed startup ends the process here, status 1 with CPython's message, as
    // python3 does. Carrying on ran the engine on a half-initialised interpreter: the
    // script form then hung in the frame loop, --exec aborted, others segfaulted.
    PyStatus init_status = McRFPy_API::init_python_with_config(config);
    if (PyStatus_Exception(init_status)) {
        Py_ExitStatusException(init_status);
    }

    // Import mcrfpy module and store reference
    McRFPy_API::mcrf_module = PyImport_ImportModule("mcrfpy");
    if (!McRFPy_API::mcrf_module) {
        PyErr_Print();
        std::cerr << "Failed to import mcrfpy module" << std::endl;
    } else {
        // default_font and default_texture are loaded on first use (#451).
    }

    // Handle different Python modes
    if (!config.python_command.empty()) {
        // Execute command from -c
        if (config.interactive_mode) {
            // Use PyRun_String to catch SystemExit
            PyObject* main_module = PyImport_AddModule("__main__");
            PyObject* main_dict = PyModule_GetDict(main_module);
            PyObject* result_obj = PyRun_String(config.python_command.c_str(),
                                              Py_file_input, main_dict, main_dict);

            if (result_obj == NULL) {
                // Check if it's SystemExit
                if (PyErr_Occurred()) {
                    PyObject *type, *value, *traceback;
                    PyErr_Fetch(&type, &value, &traceback);

                    // If it's SystemExit and we're in interactive mode, clear it
                    if (PyErr_GivenExceptionMatches(type, PyExc_SystemExit)) {
                        PyErr_Clear();
                    } else {
                        // Re-raise other exceptions
                        PyErr_Restore(type, value, traceback);
                        PyErr_Print();
                    }

                    Py_XDECREF(type);
                    Py_XDECREF(value);
                    Py_XDECREF(traceback);
                }
            } else {
                Py_DECREF(result_obj);
            }
            // -i: the REPL follows the command, as in python3 -i -c
            PyRun_InteractiveLoop(stdin, "<stdin>");
            // #584: --screenshot draws what the session set up (as after -i file)
            if (config.take_screenshot) {
                int code = engine->saveStartupScreenshot();
                McRFPy_API::api_shutdown();
                delete engine;
                return code;
            }
            McRFPy_API::api_shutdown();
            delete engine;
            return 0;
        } else {
            int result = PyRun_SimpleString(config.python_command.c_str());
            // #584: --screenshot draws what the command set up (an uncaught exception has
            // failed the run first; sys.exit() has already exited)
            if (result == 0 && config.take_screenshot) {
                int code = engine->saveStartupScreenshot();
                McRFPy_API::api_shutdown();
                delete engine;
                return code;
            }
            McRFPy_API::api_shutdown();
            delete engine;
            return result == 0 ? 0 : 1;  // an uncaught exception exits 1, as python3 -c does (-1 was 255)
        }
    }
    else if (!config.python_module.empty()) {
        // Execute module using runpy (sys.argv already set at init time)
        std::string run_module_code =
            "import runpy\n"
            "runpy.run_module('" + config.python_module + "', run_name='__main__', alter_sys=True)\n";

        int result = PyRun_SimpleString(run_module_code.c_str());
        // #584: --screenshot draws what the module set up (as for -c)
        if (result == 0 && config.take_screenshot) {
            int code = engine->saveStartupScreenshot();
            McRFPy_API::api_shutdown();
            delete engine;
            return code;
        }
        McRFPy_API::api_shutdown();
        delete engine;
        return result == 0 ? 0 : 1;  // as python3 -m does (-1 was 255)
    }
    else if (!config.script_path.empty()) {
        // Execute script file (sys.argv already set at init time). A directory runs its
        // __main__.py, as python3 does (#580); runScriptSource keeps the path in
        // tracebacks (#422).
        std::string script_path = config.script_path.string();
        std::string script_content;
        bool from_directory = false;
        if (!McRFPy_API::loadScriptFile(script_path, script_content, from_directory)) {
            McRFPy_API::api_shutdown();
            delete engine;
            return 1;
        }

        // #452: the script's directory (for a directory, the directory itself) is sys.path[0].
        int result = McRFPy_API::setScriptDir(script_path, /*main_script=*/true);
        if (result < 0) PyErr_Print();
        else result = McRFPy_API::runScriptSource(script_content, script_path);

        // Flush Python stdout/stderr to ensure output appears before engine->run() blocks
        PyObject* sys_module = PyImport_ImportModule("sys");
        if (sys_module) {
            PyObject* stdout_obj = PyObject_GetAttrString(sys_module, "stdout");
            if (stdout_obj) {
                PyObject_CallMethod(stdout_obj, "flush", NULL);
                Py_DECREF(stdout_obj);
            }
            PyObject* stderr_obj = PyObject_GetAttrString(sys_module, "stderr");
            if (stderr_obj) {
                PyObject_CallMethod(stderr_obj, "flush", NULL);
                Py_DECREF(stderr_obj);
            }
            Py_DECREF(sys_module);
        }

        // #581: a script that raised fails the run (status 1) as an uncaught callback
        // exception does (#569), before any frame runs; not under -i, and not when the
        // user asked to continue past exceptions (then the engine runs, as before).
        if (result != 0 && !config.interactive_mode) {
            McRFPy_API::signalCallbackException();
            if (McRFPy_API::shouldExit()) {
                int code = McRFPy_API::exit_code.load();
                McRFPy_API::api_shutdown();
                delete engine;
                return code;
            }
        }

        if (config.interactive_mode) {
            // Even if script had SystemExit, continue to interactive mode
            if (result != 0) {
                // Check if it was SystemExit
                if (PyErr_Occurred()) {
                    PyObject *type, *value, *traceback;
                    PyErr_Fetch(&type, &value, &traceback);

                    if (PyErr_GivenExceptionMatches(type, PyExc_SystemExit)) {
                        PyErr_Clear();
                        result = 0; // Don't exit with error
                    } else {
                        PyErr_Restore(type, value, traceback);
                        PyErr_Print();
                    }

                    Py_XDECREF(type);
                    Py_XDECREF(value);
                    Py_XDECREF(traceback);
                }
            }
            // Run interactive mode after script
            PyRun_InteractiveLoop(stdin, "<stdin>");
        }

        // #584: --screenshot: draw what the script set up, save it, exit; no frames.
        if (config.take_screenshot) {
            int code = engine->saveStartupScreenshot();
            McRFPy_API::api_shutdown();
            delete engine;
            return code;
        }

        // #505: invoked as python*, a script is a plain interpreter run: it ends with the
        // script. (sys.exit() already left through PyErr_Print inside runScriptSource, with
        // the script's own status; an uncaught exception has printed its traceback.)
        if (config.plain_interpreter && !config.run_forever) {
            McRFPy_API::api_shutdown();
            delete engine;
            return result == 0 ? 0 : 1;
        }

        // #677: headless, nothing can advance the clock once the script has returned.
        if (config.headless && !config.run_forever && !config.interactive_mode) {
            return end_headless_run(engine, script_path);
        }

        // Run the game engine after script execution
        engine->run();

        McRFPy_API::api_shutdown();
        delete engine;
        // Return exception exit code if signaled
        if (McRFPy_API::shouldExit()) {
            return McRFPy_API::exit_code.load();
        }
        return result;
    }
    else if (config.interactive_mode) {
        // Interactive Python interpreter (only if explicitly requested with -i)
        // Note: pyconfig.inspect is set at init time based on config.interactive_mode
        // #714: --exec scripts run first, then the REPL opens (as `python -i x.py` does);
        // they were silently skipped. One that cannot be loaded ends the run (#580).
        if (!engine->executeStartupScripts()) {
            McRFPy_API::api_shutdown();
            delete engine;
            return 1;
        }
        PyRun_InteractiveLoop(stdin, "<stdin>");
        // #584: --screenshot draws what the session set up when it ends (as after -i file)
        if (config.take_screenshot) {
            int code = engine->saveStartupScreenshot();
            McRFPy_API::api_shutdown();
            delete engine;
            return code;
        }
        McRFPy_API::api_shutdown();
        delete engine;
        return 0;
    }
    else if (!config.exec_scripts.empty()) {
        // Execute startup scripts on the existing engine (not in constructor to prevent double-execution)
        if (!engine->executeStartupScripts()) {  // #580: a script that can't be loaded
            McRFPy_API::api_shutdown();
            delete engine;
            return 1;
        }

        // A script that called sys.exit() has already decided the outcome.
        if (McRFPy_API::shouldExit()) {
            int code = McRFPy_API::exit_code.load();
            McRFPy_API::api_shutdown();
            delete engine;
            return code;
        }

        // #584: --screenshot is the outcome the scripts asked for: draw the scene they set
        // up, save it, exit (0 if written, 1 if not). No frames run, so #350 does not apply.
        if (config.take_screenshot) {
            int code = engine->saveStartupScreenshot();
            McRFPy_API::api_shutdown();
            delete engine;
            return code;
        }

        // #350, #677: headless, the frame loop would spin forever on a frozen clock (step()
        // is the only one). The run ends as the script form's does; a script that died
        // during setup has already failed the run (#581).
        if (config.headless && !config.run_forever) {
            return end_headless_run(engine, "--exec scripts");
        }

        engine->run();
        McRFPy_API::api_shutdown();
        delete engine;
        // Return exception exit code if signaled
        if (McRFPy_API::shouldExit()) {
            return McRFPy_API::exit_code.load();
        }
        return 0;
    }

    delete engine;
    return 0;
}
