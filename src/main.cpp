#include "Display.h"
#include "Common.h"
#include "PyWrap.h"
#include "GameEngine.h"
#include "CommandLineParser.h"
#include "McRogueFaceConfig.h"
#include "McRFPy_API.h"
#include "PyFont.h"
#include "PyTexture.h"
#include <Python.h>
#include <iostream>
#include <fstream>
#include <filesystem>

// Forward declarations
int run_game_engine(const McRogueFaceConfig& config);
int run_python_interpreter(const McRogueFaceConfig& config);

int main(int argc, char* argv[])
{
    McRogueFaceConfig config;
    CommandLineParser parser(argc, argv);

    auto parse_result = parser.parse(config);
    if (parse_result.should_exit) {
        return parse_result.exit_code;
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
    }
}

int run_game_engine(const McRogueFaceConfig& config)
{
    GameEngine g(config);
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
        int result = McRFPy_API::setMainScriptDir(script_path);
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

        // #350: headless --exec that falls off the end without exiting is an error.
        //
        // step() is the only headless clock, so the run loop cannot advance timers on
        // its own: entering it here used to spin forever with a frozen clock, and any
        // headless script with a pending timer hung until it was killed. Worse, a
        // script that died during setup registered no timers, auto-exited 0, and was
        // scored as a passing test.
        //
        // An --exec script must state its outcome with sys.exit(). If a long-lived
        // headless process is genuinely wanted (a server, a REPL host), say so with
        // --run-forever.
        if (config.headless && !config.run_forever) {
            std::cerr << "mcrogueface: --exec scripts finished without calling sys.exit().\n"
                      << "  In headless mode the engine cannot advance time on its own: "
                      << "mcrfpy.step() is the clock.\n"
                      << "  End the script with sys.exit(0), or pass --run-forever to keep "
                      << "the process alive.\n";
            McRFPy_API::api_shutdown();
            delete engine;
            return 1;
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
