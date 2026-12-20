// EmscriptenStubs.cpp - Stub implementations for missing POSIX functions in Emscripten
// These functions are referenced by Python's posixmodule and timemodule but not available in WASM

#ifdef __EMSCRIPTEN__

#include <sys/types.h>
#include <sys/resource.h>
#include <wchar.h>
#include <errno.h>
#include <emscripten.h>
#include <Python.h>
#include <string>
#include <cstring>
#include <cstdio>
#include "Resources.h"
#include "GameEngine.h"
#include "devtools/PyExec.h"

extern "C" {

// wait3 and wait4 are BSD-style wait functions not available in Emscripten
// Python's posixmodule references them but they're not critical for WASM
pid_t wait3(int *status, int options, struct rusage *rusage) {
    errno = ENOSYS;
    return -1;
}

pid_t wait4(pid_t pid, int *status, int options, struct rusage *rusage) {
    errno = ENOSYS;
    return -1;
}

// wcsftime - wide character strftime, used by Python's timemodule
// Provide a minimal implementation that returns 0 (no characters written)
size_t wcsftime(wchar_t *wcs, size_t maxsize, const wchar_t *format, const struct tm *timeptr) {
    // In a full implementation, this would format time as wide chars
    // For WASM, just return 0 to indicate nothing written
    if (maxsize > 0) {
        wcs[0] = L'\0';
    }
    return 0;
}

// =============================================================================
// JavaScript-callable Python execution functions
// =============================================================================

// Run a Python string and return the result code (0 = success, -1 = error)
EMSCRIPTEN_KEEPALIVE
int run_python_string(const char* code) {
    if (!Py_IsInitialized()) {
        return -1;
    }
    return PyRun_SimpleString(code);
}

// Run Python code and capture stdout/stderr as a string
// Returns a pointer to a static buffer (caller should copy immediately)
static std::string python_output_buffer;

// #730 (plan-730-native-console D2): the page's REPL panel and the WASM test harness's channel,
// on the developer tools' executor (mcrf::PyExec): compiled as "eval", else "exec", once; run in
// __main__ with nothing added to it; an expression's value through sys.displayhook. The result
// is one string: everything written to stdout (the value included), then everything written to
// stderr (the traceback included). A SystemExit is reported, never ends the page's interpreter.
// Called while a run is in progress, it runs nothing and says so.
EMSCRIPTEN_KEEPALIVE
const char* run_python_string_with_output(const char* code) {
    if (!Py_IsInitialized()) {
        python_output_buffer = "Error: Python not initialized";
        return python_output_buffer.c_str();
    }

    // CRITICAL: Clear any lingering error state before execution
    // This prevents "clogged" interpreter state from previous errors
    if (PyErr_Occurred()) {
        PyErr_Clear();
    }

    auto channel = std::make_shared<mcrf::ConsoleChannel>();
    const auto result = mcrf::PyExec::run(code, mcrf::PyExec::Mode::EvalOrExec, "<repl>", channel,
                                          /*colour=*/false, mcrf::PyExec::ExitPolicy::Report);
    if (result == mcrf::PyExec::Result::Refused) {
        // Called from inside a run (code the REPL runs called back into the page): nothing ran.
        python_output_buffer = "Error: not run: another Python command is running (the REPL does not nest)\n";
        return python_output_buffer.c_str();
    }
    std::string out, err;
    for (const auto& c : channel->take())
        (c.stream == mcrf::ConsoleChannel::Stream::Out ? out : err) += c.text;
    python_output_buffer = out + err;
    return python_output_buffer.c_str();
}

// Reset the Python environment (re-run game.py)
// Returns 0 when /scripts/game.py ran to completion, -1 when Python is not initialized,
// 1 when game.py could not be read or raised (#715). The exception is printed once, to
// stderr, like a startup failure (#581); it is never swallowed into a success return.
// Not print_callback_exception(): that latches the run's exit status (#569), and a failed
// reset must leave the page running so the caller can fix the script and reset again.
EMSCRIPTEN_KEEPALIVE
int reset_python_environment() {
    if (!Py_IsInitialized()) {
        return -1;
    }

    // Clear any lingering error state first
    if (PyErr_Occurred()) {
        PyErr_Clear();
    }

    PyObject* main_module = PyImport_AddModule("__main__");  // borrowed
    if (!main_module) {
        PyErr_Print();
        return 1;
    }
    PyObject* main_dict = PyModule_GetDict(main_module);     // borrowed

    // Drop a cached game module so a later `import game` sees the new source
    PyObject* modules = PyImport_GetModuleDict();            // borrowed
    if (modules && PyDict_GetItemString(modules, "game") &&
        PyDict_DelItemString(modules, "game") < 0) {
        PyErr_Print();
        return 1;
    }

    FILE* fp = fopen("/scripts/game.py", "r");
    if (!fp) {
        fprintf(stderr, "mcrogueface: reset failed: cannot open /scripts/game.py: %s\n",
                strerror(errno));
        return 1;
    }
    // closeit=1: PyRun_FileEx closes fp. The filename gives the traceback its source lines.
    PyObject* run = PyRun_FileEx(fp, "/scripts/game.py", Py_file_input, main_dict, main_dict, 1);
    if (!run) {
        if (PyErr_ExceptionMatches(PyExc_SystemExit)) {
            // PyErr_Print() would exit the process; a reset that sys.exit()s has failed.
            fprintf(stderr, "mcrogueface: reset failed: /scripts/game.py called sys.exit()\n");
            PyErr_Clear();
        } else {
            PyErr_Print();
            fprintf(stderr, "mcrogueface: reset failed: /scripts/game.py raised\n");
        }
        return 1;
    }
    Py_DECREF(run);
    return 0;
}

// =============================================================================
// Interpreter health check functions (for debugging)
// =============================================================================

static std::string python_state_buffer;

// Check the current state of the Python interpreter
// Returns: "OK", "NOT_INITIALIZED", or "ERROR_SET: <message>"
EMSCRIPTEN_KEEPALIVE
const char* get_python_state() {
    if (!Py_IsInitialized()) {
        return "NOT_INITIALIZED";
    }

    if (PyErr_Occurred()) {
        PyObject *ptype, *pvalue, *ptraceback;
        PyErr_Fetch(&ptype, &pvalue, &ptraceback);

        python_state_buffer = "ERROR_SET: ";
        if (pvalue) {
            PyObject* str = PyObject_Str(pvalue);
            if (str) {
                const char* err_str = PyUnicode_AsUTF8(str);
                if (err_str) {
                    python_state_buffer += err_str;
                }
                Py_DECREF(str);
            }
        } else {
            python_state_buffer += "Unknown error";
        }

        // Restore the error so caller can decide what to do
        PyErr_Restore(ptype, pvalue, ptraceback);
        return python_state_buffer.c_str();
    }

    return "OK";
}

// Clear any pending Python error state
EMSCRIPTEN_KEEPALIVE
void clear_python_error() {
    if (Py_IsInitialized() && PyErr_Occurred()) {
        PyErr_Clear();
    }
}

// Get a count of items in Python's global namespace (for debugging memory leaks)
EMSCRIPTEN_KEEPALIVE
int get_python_globals_count() {
    if (!Py_IsInitialized()) {
        return -1;
    }

    PyObject* main_module = PyImport_AddModule("__main__");
    PyObject* main_dict = PyModule_GetDict(main_module);
    return (int)PyDict_Size(main_dict);
}

// Flush IDBFS to IndexedDB (called from Python via mcrfpy._sync_storage())
EMSCRIPTEN_KEEPALIVE
void sync_storage() {
    EM_ASM(
        FS.syncfs(false, function(err) {
            if (err) {
                console.error('McRogueFace: Failed to sync /save/ to IndexedDB:', err);
            }
        });
    );
}

// Notify the engine that the browser canvas was resized (called from JS)
EMSCRIPTEN_KEEPALIVE
void notify_canvas_resize(int width, int height) {
    // Forward to SDL so it generates a proper resize event
    if (Resources::game && Resources::game->platformWindow()) {
        Resources::game->platformWindow()->setSize(mcrf::Vector2u(width, height));
    }
}

} // extern "C"

#endif // __EMSCRIPTEN__
