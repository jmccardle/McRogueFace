#include "PyClipboard.h"
#include "McRFPy_API.h"
#include "McRFPy_Doc.h"
#include "GameEngine.h"
#include "Utf8.h"  // #477
#include <cstring>
#include <string>

#if defined(MCRF_HEADLESS)
// No window system: the in-process store is the only clipboard.
#elif defined(MCRF_SDL2)
#ifdef __EMSCRIPTEN__
#include <SDL.h>
#else
#include <SDL2/SDL.h>
#endif
#else
#include <SFML/Window/Clipboard.hpp>
#endif

// The headless clipboard (#592): what set() stored, for get() to return.
static std::string headless_store;

// Whether this run has a window system to hold the clipboard.
// Returns -1 with an error set, 0 for the in-process store, 1 for the system clipboard.
static int use_system_clipboard()
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
        return -1;
    }
#if defined(MCRF_HEADLESS)
    return 0;
#else
    return game->isHeadless() ? 0 : 1;
#endif
}

static PyObject* clipboard_get(PyObject* self, PyObject* Py_UNUSED(args))
{
    int sys = use_system_clipboard();
    if (sys < 0) return NULL;
    if (sys == 0) return PyUnicode_DecodeUTF8(headless_store.data(), headless_store.size(), "strict");
#if defined(MCRF_HEADLESS)
    Py_UNREACHABLE();
#elif defined(MCRF_SDL2)
    SDL_ClearError();
    char* text = SDL_GetClipboardText();   // never NULL: "" on failure, with the error set
    if (!text) return PyErr_NoMemory();
    if (!*text && *SDL_GetError()) {
        SDL_free(text);
        PyErr_Format(PyExc_RuntimeError, "clipboard.get(): %s", SDL_GetError());
        return NULL;
    }
    PyObject* r = PyUnicode_DecodeUTF8(text, std::strlen(text), "strict");
    SDL_free(text);
    return r;
#else
    const std::string text = mcrf::to_utf8(sf::Clipboard::getString());
    return PyUnicode_DecodeUTF8(text.data(), text.size(), "strict");
#endif
}

static PyObject* clipboard_set(PyObject* self, PyObject* arg)
{
    if (!PyUnicode_Check(arg)) {
        PyErr_Format(PyExc_TypeError, "clipboard.set() takes a str, not %.200s", Py_TYPE(arg)->tp_name);
        return NULL;
    }
    Py_ssize_t n = 0;
    const char* s = PyUnicode_AsUTF8AndSize(arg, &n);   // UnicodeEncodeError for a lone surrogate
    if (!s) return NULL;
    // No system clipboard carries a NUL (SDL takes a C string); refuse it on every backend,
    // headless included, so a test cannot pass on text the real clipboard would cut short.
    if (std::memchr(s, '\0', static_cast<size_t>(n))) {
        PyErr_SetString(PyExc_ValueError, "clipboard text cannot contain a NUL character ('\\x00')");
        return NULL;
    }
    int sys = use_system_clipboard();
    if (sys < 0) return NULL;
    std::string text(s, static_cast<size_t>(n));
    if (sys == 0) {
        headless_store = std::move(text);
        Py_RETURN_NONE;
    }
#if defined(MCRF_HEADLESS)
    Py_UNREACHABLE();
#elif defined(MCRF_SDL2)
    if (SDL_SetClipboardText(text.c_str()) < 0) {
        PyErr_Format(PyExc_RuntimeError, "clipboard.set(): %s", SDL_GetError());
        return NULL;
    }
    Py_RETURN_NONE;
#else
    sf::Clipboard::setString(mcrf::from_utf8(text));
    Py_RETURN_NONE;
#endif
}

static PyMethodDef clipboard_methods[] = {
    {"get", (PyCFunction)clipboard_get, METH_NOARGS,
     MCRF_METHOD(clipboard, get,
         MCRF_SIG("()", "str"),
         MCRF_DESC("Return the text on the clipboard ('' when there is none)."),
         MCRF_RETURNS("str: the clipboard's text")
         MCRF_RAISES("UnicodeDecodeError", "the system clipboard holds text that is not valid UTF-8 (a lone surrogate)")
         MCRF_NOTE("Windowed: the system clipboard. Headless: the text set() last stored in this "
                   "process, '' at first. Web: a clipboard inside the page, not the browser's.")
     )},
    {"set", (PyCFunction)clipboard_set, METH_O,
     MCRF_METHOD(clipboard, set,
         MCRF_SIG("(text: str)", "None"),
         MCRF_DESC("Put text on the clipboard, replacing what was there."),
         MCRF_ARGS_START
         MCRF_ARG("text", "The text to copy")
         MCRF_RETURNS("None")
         MCRF_RAISES("TypeError", "text is not a str")
         MCRF_RAISES("ValueError", "text contains a NUL character, which no clipboard carries")
         MCRF_NOTE("Windowed: the system clipboard. Headless: a store inside this process, so "
                   "tests never touch a desktop clipboard. Web: a clipboard inside the page, not "
                   "the browser's.")
     )},
    {NULL, NULL, 0, NULL}
};

static PyModuleDef clipboard_module = {
    PyModuleDef_HEAD_INIT,
    "mcrfpy.clipboard",
    "Clipboard text: get() -> str and set(text: str).\n\n"
    "Windowed desktop builds use the system clipboard. Headless runs (--headless) use a store\n"
    "inside the process that starts empty, so tests never touch a desktop clipboard. The web\n"
    "build keeps the text inside the page: SDL 2 has no browser clipboard, so text set there\n"
    "cannot be pasted into another tab, and text copied elsewhere is not seen by get().\n\n"
    "Example:\n"
    "    term.on_select = mcrfpy.clipboard.set        # copy a terminal selection\n"
    "    term.paste(mcrfpy.clipboard.get())           # paste into a terminal\n",
    -1,
    clipboard_methods
};

PyObject* PyClipboard::init_module()
{
    return PyModule_Create(&clipboard_module);
}
