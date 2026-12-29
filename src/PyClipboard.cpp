#include "PyClipboard.h"
#include "Clipboard.h"   // #730: the backends, shared with the native widgets
#include "McRFPy_Doc.h"
#include <string>

// A failed mcrf::clipboard call as the Python exception the module documents.
static void raise_status(mcrf::clipboard::Status st, const char* what, const std::string& error)
{
    switch (st) {
        case mcrf::clipboard::Status::NoEngine:
            PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
            break;
        case mcrf::clipboard::Status::ContainsNul:
            PyErr_SetString(PyExc_ValueError, "clipboard text cannot contain a NUL character ('\\x00')");
            break;
        default:
            PyErr_Format(PyExc_RuntimeError, "%s: %s", what, error.c_str());
            break;
    }
}

static PyObject* clipboard_get(PyObject* self, PyObject* Py_UNUSED(args))
{
    std::string text, error;
    auto st = mcrf::clipboard::get(text, &error);
    if (st != mcrf::clipboard::Status::Ok) {
        raise_status(st, "clipboard.get()", error);
        return NULL;
    }
    return PyUnicode_DecodeUTF8(text.data(), static_cast<Py_ssize_t>(text.size()), "strict");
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
    std::string error;
    auto st = mcrf::clipboard::set(std::string(s, static_cast<size_t>(n)), &error);
    if (st != mcrf::clipboard::Status::Ok) {
        raise_status(st, "clipboard.set()", error);
        return NULL;
    }
    Py_RETURN_NONE;
}

static PyMethodDef clipboard_methods[] = {
    {"get", (PyCFunction)clipboard_get, METH_NOARGS,
     MCRF_METHOD(clipboard, get,
         MCRF_SIG("()", "str"),
         MCRF_DESC("Return the text on the clipboard ('' when there is none)."),
         MCRF_RETURNS("str: the clipboard's text")
         MCRF_RAISES("UnicodeDecodeError", "the system clipboard holds text that is not valid UTF-8 (a lone surrogate)")
         MCRF_NOTE("Windowed: the system clipboard. Headless: the text set() last stored in this "
                   "process, '' at first. Web: text set() stored or the user last pasted into the "
                   "canvas; text copied outside the page is seen only once it is pasted.")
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
                   "tests never touch a desktop clipboard. Web: the browser's clipboard; the "
                   "browser answers later, so a refusal is printed on stderr, not raised.")
     )},
    {NULL, NULL, 0, NULL}
};

static PyModuleDef clipboard_module = {
    PyModuleDef_HEAD_INIT,
    "mcrfpy.clipboard",
    "Clipboard text: get() -> str and set(text: str).\n\n"
    "Windowed desktop builds use the system clipboard. Headless runs (--headless) use a store\n"
    "inside the process that starts empty, so tests never touch a desktop clipboard. On the web\n"
    "set() writes the browser's clipboard, and get() returns what set() stored or what the user\n"
    "last pasted into the canvas (text copied elsewhere is seen once it is pasted).\n\n"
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
