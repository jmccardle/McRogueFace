// #730 (plan-730-native-console §2.4): see PyExec.h.
#include "devtools/PyExec.h"
#include "PyWrap.h"
#include "McRFPy_Doc.h"
#include <cassert>
#include <new>

namespace mcrf {

// ---- ConsoleChannel --------------------------------------------------------------------------

void ConsoleChannel::write(Stream s, const std::string& text)
{
    if (text.empty()) return;
    std::lock_guard<std::mutex> g(m_);
    if (!pending_.empty() && pending_.back().stream == s) pending_.back().text += text;
    else pending_.push_back({s, text});
}

std::vector<ConsoleChannel::Chunk> ConsoleChannel::take()
{
    std::lock_guard<std::mutex> g(m_);
    std::vector<Chunk> out;
    out.swap(pending_);
    return out;
}

bool ConsoleChannel::empty()
{
    std::lock_guard<std::mutex> g(m_);
    return pending_.empty();
}

}  // namespace mcrf

// ---- ConsoleStream: the file object sys.stdout / sys.stderr are during a run -------------------

namespace {

typedef struct {
    PyObject_HEAD
    std::weak_ptr<mcrf::ConsoleChannel> channel;   // placement-new'd (tp_alloc zero-fills)
    mcrf::ConsoleChannel::Stream stream;
    bool colour;
} PyConsoleStreamObject;

PyObject* stream_write(PyConsoleStreamObject* self, PyObject* arg)
{
    if (!PyUnicode_Check(arg)) {
        PyErr_Format(PyExc_TypeError, "write() argument must be str, not %.100s", Py_TYPE(arg)->tp_name);
        return nullptr;
    }
    const Py_ssize_t n = PyUnicode_GetLength(arg);
    if (auto ch = self->channel.lock()) {
        // backslashreplace: a lone surrogate is shown, never an error from print()
        mcrf::PyRef bytes(PyUnicode_AsEncodedString(arg, "utf-8", "backslashreplace"));
        if (!bytes) return nullptr;
        ch->write(self->stream, std::string(PyBytes_AS_STRING(bytes.get()), PyBytes_GET_SIZE(bytes.get())));
    }
    return PyLong_FromSsize_t(n);
}

PyObject* stream_none(PyObject*, PyObject*) { Py_RETURN_NONE; }
PyObject* stream_true(PyObject*, PyObject*) { Py_RETURN_TRUE; }
PyObject* stream_false(PyObject*, PyObject*) { Py_RETURN_FALSE; }

PyObject* stream_isatty(PyConsoleStreamObject* self, PyObject*)
{
    return PyBool_FromLong(self->colour);
}

PyObject* stream_fileno(PyObject*, PyObject*)
{
    mcrf::PyRef io(PyImport_ImportModule("io"));
    if (!io) return nullptr;
    mcrf::PyRef unsupported(PyObject_GetAttrString(io.get(), "UnsupportedOperation"));
    if (!unsupported) return nullptr;
    PyErr_SetString(unsupported.get(), "the developer console's stream has no file descriptor");
    return nullptr;
}

PyObject* stream_encoding(PyObject*, void*) { return PyUnicode_FromString("utf-8"); }
PyObject* stream_errors(PyObject*, void*) { return PyUnicode_FromString("strict"); }
PyObject* stream_closed(PyObject*, void*) { Py_RETURN_FALSE; }
PyObject* stream_name(PyConsoleStreamObject* self, void*)
{
    return PyUnicode_FromString(self->stream == mcrf::ConsoleChannel::Stream::Out ? "<console stdout>"
                                                                                   : "<console stderr>");
}

PyMethodDef stream_methods[] = {
    {"write", (PyCFunction)stream_write, METH_O,
     MCRF_METHOD(ConsoleStream, write, MCRF_SIG("(s: str)", "int"), MCRF_DESC("Append s to the console's output; returns len(s)."))},
    {"flush", stream_none, METH_NOARGS,
     MCRF_METHOD(ConsoleStream, flush, MCRF_SIG("()", "None"), MCRF_DESC("Nothing to flush: the console drains its output each frame."))},
    {"close", stream_none, METH_NOARGS,
     MCRF_METHOD(ConsoleStream, close, MCRF_SIG("()", "None"), MCRF_DESC("Does nothing: the stream stays open."))},
    {"isatty", (PyCFunction)stream_isatty, METH_NOARGS,
     MCRF_METHOD(ConsoleStream, isatty, MCRF_SIG("()", "bool"), MCRF_DESC("Whether the console shows colour (terminal-aware code colours its output)."))},
    {"writable", stream_true, METH_NOARGS,
     MCRF_METHOD(ConsoleStream, writable, MCRF_SIG("()", "bool"), MCRF_DESC("True."))},
    {"readable", stream_false, METH_NOARGS,
     MCRF_METHOD(ConsoleStream, readable, MCRF_SIG("()", "bool"), MCRF_DESC("False."))},
    {"seekable", stream_false, METH_NOARGS,
     MCRF_METHOD(ConsoleStream, seekable, MCRF_SIG("()", "bool"), MCRF_DESC("False."))},
    {"fileno", stream_fileno, METH_NOARGS,
     MCRF_METHOD(ConsoleStream, fileno, MCRF_SIG("()", "int"), MCRF_DESC("The stream has no file descriptor."), MCRF_RAISES("io.UnsupportedOperation", "always"))},
    {nullptr, nullptr, 0, nullptr}};

PyGetSetDef stream_getset[] = {
    {"encoding", stream_encoding, nullptr, MCRF_PROPERTY(encoding, "Always 'utf-8' (str, read-only)."), nullptr},
    {"errors", stream_errors, nullptr, MCRF_PROPERTY(errors, "Always 'strict' (str, read-only)."), nullptr},
    {"closed", stream_closed, nullptr, MCRF_PROPERTY(closed, "Always False (bool, read-only)."), nullptr},
    {"name", (getter)stream_name, nullptr, MCRF_PROPERTY(name, "The stream's name (str, read-only)."), nullptr},
    {nullptr, nullptr, nullptr, nullptr, nullptr}};

// Not in any module (never constructed from Python: no tp_new), so not in the stubs.
PyTypeObject PyConsoleStreamType = {
    .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "_mcrf_console.ConsoleStream",
    .tp_basicsize = sizeof(PyConsoleStreamObject),
    .tp_itemsize = 0,
    .tp_dealloc = (destructor)[](PyObject* self) {
        auto* obj = (PyConsoleStreamObject*)self;
        obj->channel.~weak_ptr();
        Py_TYPE(self)->tp_free(self);
    },
    .tp_flags = Py_TPFLAGS_DEFAULT,
    .tp_doc = PyDoc_STR("The developer console's sys.stdout / sys.stderr during a run (#730)."),
    .tp_methods = stream_methods,
    .tp_getset = stream_getset,
};

bool g_running = false;

// The frames before the first one whose code is in `filename` (the executor's, codeop's) are
// not the user's. New reference: the first user frame's traceback, or None.
PyObject* userTraceback(PyObject* tb, const char* filename)
{
    mcrf::PyRef cur(Py_NewRef(tb ? tb : Py_None));
    while (cur.get() != Py_None) {
        mcrf::PyRef frame(PyObject_GetAttrString(cur.get(), "tb_frame"));
        mcrf::PyRef code(frame ? PyObject_GetAttrString(frame.get(), "f_code") : nullptr);
        mcrf::PyRef name(code ? PyObject_GetAttrString(code.get(), "co_filename") : nullptr);
        if (!name) return nullptr;
        const char* s = PyUnicode_Check(name.get()) ? PyUnicode_AsUTF8(name.get()) : nullptr;
        if (!s) PyErr_Clear();
        if (s && std::string(s) == filename) return cur.release();
        mcrf::PyRef next(PyObject_GetAttrString(cur.get(), "tb_next"));
        if (!next) return nullptr;
        cur = std::move(next);
    }
    return cur.release();
}

// str(obj), or a placeholder: never fails, never leaves an error.
std::string safeStr(PyObject* obj)
{
    mcrf::PyRef s(PyObject_Str(obj));
    const char* c = s ? PyUnicode_AsUTF8(s.get()) : nullptr;
    if (!c) {
        PyErr_Clear();
        return "(str() raised)";
    }
    return c;
}

// The error report of a non-exit exception (owned reference `exc`): sys.last_* as
// code.InteractiveInterpreter sets them, then the traceback (from the user's code) printed into
// `err`. Leaves no error set.
void reportError(PyObject* exc, const char* filename, PyObject* err, mcrf::ConsoleChannel& channel, bool colour)
{
    PyObject* type = (PyObject*)Py_TYPE(exc);
    mcrf::PyRef tb(PyException_GetTraceback(exc));
    if (PySys_SetObject("last_exc", exc) < 0 || PySys_SetObject("last_type", type) < 0 ||
        PySys_SetObject("last_value", exc) < 0 || PySys_SetObject("last_traceback", tb ? tb.get() : Py_None) < 0)
        PyErr_Clear();
    bool ok = false;
    {
        mcrf::PyRef user_tb(userTraceback(tb.get(), filename));
        mcrf::PyRef traceback(user_tb ? PyImport_ImportModule("traceback") : nullptr);
        mcrf::PyRef print(traceback ? PyObject_GetAttrString(traceback.get(), "print_exception") : nullptr);
        mcrf::PyRef args(print ? PyTuple_Pack(3, type, exc, user_tb.get()) : nullptr);
        mcrf::PyRef kw(args ? PyDict_New() : nullptr);
        if (kw && PyDict_SetItemString(kw.get(), "file", err) == 0 &&
            PyDict_SetItemString(kw.get(), "colorize", colour ? Py_True : Py_False) == 0) {
            mcrf::PyRef r(PyObject_Call(print.get(), args.get(), kw.get()));
            ok = static_cast<bool>(r);
        }
    }
    if (!ok) {
        // #392's rule: the error is still shown when its traceback cannot be.
        mcrf::PyRef fmt_exc(PyErr_GetRaisedException());
        std::string msg = std::string(Py_TYPE(exc)->tp_name) + ": " + safeStr(exc) +
                          " (traceback formatting raised ";
        msg += fmt_exc ? std::string(Py_TYPE(fmt_exc.get())->tp_name) + ": " + safeStr(fmt_exc.get()) : "an error";
        msg += ")\n";
        channel.write(mcrf::ConsoleChannel::Stream::Err, msg);
    }
}

}  // namespace

namespace mcrf {

bool PyExec::running()
{
    return g_running;
}

PyObject* PyExec::makeStream(const std::shared_ptr<ConsoleChannel>& channel, ConsoleChannel::Stream stream, bool colour)
{
    if (!(PyConsoleStreamType.tp_flags & Py_TPFLAGS_READY) && PyType_Ready(&PyConsoleStreamType) < 0) return nullptr;
    auto* self = (PyConsoleStreamObject*)PyConsoleStreamType.tp_alloc(&PyConsoleStreamType, 0);
    if (!self) return nullptr;
    new (&self->channel) std::weak_ptr<ConsoleChannel>(channel);
    self->stream = stream;
    self->colour = colour;
    return (PyObject*)self;
}

PyExec::Result PyExec::run(const std::string& src, Mode mode, const char* filename,
                           const std::shared_ptr<ConsoleChannel>& channel, bool colour, ExitPolicy exit_policy)
{
    assert(!PyErr_Occurred());
    if (g_running) return Result::Refused;
    g_running = true;
    struct Guard { ~Guard() { g_running = false; } } guard;

    auto internal = [&](const char* where) {
        // The executor itself failed (no memory, a missing stdlib module): reported, never raised.
        mcrf::PyRef e(PyErr_GetRaisedException());
        channel->write(ConsoleChannel::Stream::Err, std::string("developer console: ") + where + ": " +
                                                        (e ? std::string(Py_TYPE(e.get())->tp_name) + ": " + safeStr(e.get())
                                                           : std::string("failed")) + "\n");
        return Result::Error;
    };

    PyObject* main = PyImport_AddModule("__main__");   // borrowed
    PyObject* globals = main ? PyModule_GetDict(main) : nullptr;
    if (!globals) return internal("no __main__");
    PyRef out(makeStream(channel, ConsoleChannel::Stream::Out, colour));
    PyRef err(out ? makeStream(channel, ConsoleChannel::Stream::Err, colour) : nullptr);
    PyRef source(err ? PyUnicode_DecodeUTF8(src.data(), (Py_ssize_t)src.size(), "replace") : nullptr);
    if (!source) return internal("preparing the run");

    // 1. Compile, once.
    PyRef code;
    bool is_eval = false;
    if (mode == Mode::Single) {
        PyRef codeop(PyImport_ImportModule("codeop"));
        if (!codeop) return internal("importing codeop");
        code = PyRef(PyObject_CallMethod(codeop.get(), "compile_command", "Oss", source.get(), filename, "single"));
        if (code && code.get() == Py_None) return Result::Incomplete;
    } else {
        PyObject* builtins = PyEval_GetBuiltins();   // borrowed
        PyObject* compile = builtins ? PyDict_GetItemString(builtins, "compile") : nullptr;   // borrowed
        if (!compile) return internal("no builtins.compile");
        auto compileAs = [&](const char* how) {
            PyRef args(Py_BuildValue("(Oss)", source.get(), filename, how));
            PyRef kw(args ? Py_BuildValue("{s:O}", "dont_inherit", Py_True) : nullptr);
            return PyRef(kw ? PyObject_Call(compile, args.get(), kw.get()) : nullptr);
        };
        code = compileAs("eval");
        is_eval = static_cast<bool>(code);
        if (!code && PyErr_ExceptionMatches(PyExc_SyntaxError)) {
            PyErr_Clear();
            code = compileAs("exec");
        }
    }
    if (!code) {
        PyRef exc(PyErr_GetRaisedException());
        reportError(exc.get(), filename, err.get(), *channel, colour);
        assert(!PyErr_Occurred());
        return Result::Error;
    }

    // 2. The streams, for the run only.
    PyRef old_out(Py_XNewRef(PySys_GetObject("stdout")));
    PyRef old_err(Py_XNewRef(PySys_GetObject("stderr")));
    if (PySys_SetObject("stdout", out.get()) < 0 || PySys_SetObject("stderr", err.get()) < 0) {
        PySys_SetObject("stdout", old_out.get());
        return internal("redirecting sys.stdout");
    }

    // 3. Run, once, in __main__.
    PyRef result(PyEval_EvalCode(code.get(), globals, globals));
    if (result && is_eval) {
        PyObject* hook = PySys_GetObject("displayhook");   // borrowed
        if (!hook) PyErr_SetString(PyExc_RuntimeError, "lost sys.displayhook");
        else result = PyRef(PyObject_CallOneArg(hook, result.get()));
    }
    PyRef exc(result ? nullptr : PyErr_GetRaisedException());

    // 4. Restore each stream that is still ours (code that set its own keeps its choice).
    auto restore = [](const char* name, PyObject* ours, PyObject* old) {
        if (PySys_GetObject(name) == ours && PySys_SetObject(name, old) < 0) PyErr_Clear();
    };
    restore("stdout", out.get(), old_out.get());
    restore("stderr", err.get(), old_err.get());

    if (!exc) {
        assert(!PyErr_Occurred());
        return Result::Done;
    }
    if (exit_policy == ExitPolicy::Defer && PyErr_GivenExceptionMatches(exc.get(), PyExc_SystemExit)) {
        // #557: deferred inside a frame (the frame unwinds and the engine exits at the top);
        // outside one, PyErr_Print() exits now, as a top-level sys.exit().
        PyErr_SetRaisedException(exc.release());
        print_console_exception();
        assert(!PyErr_Occurred());
        return Result::ExitDeferred;
    }
    reportError(exc.get(), filename, err.get(), *channel, colour);
    assert(!PyErr_Occurred());
    return Result::Error;
}

}  // namespace mcrf
