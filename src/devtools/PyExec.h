#pragma once
// #730 (plan-730-native-console §2.4): mcrf::PyExec, the one executor for Python typed at the
// developer tools (the console's input line, the code editor) and at the web page's REPL panel.
//
//   - Compile once, run once: the input line compiles with codeop (an incomplete statement is
//     reported as Incomplete, nothing runs); the editor and the web REPL compile as "eval", else
//     as "exec". Nothing is executed twice (the old ImGui console re-ran a raising expression).
//   - Runs in __main__'s namespace; adds nothing to it. Expression values go through
//     sys.displayhook (so `_` is set and a custom displayhook is honoured).
//   - sys.stdout / sys.stderr are ConsoleStream objects for the run only, restored on every path
//     (unless the code assigned its own: REPL semantics). A ConsoleStream writes into a
//     ConsoleChannel, a mutex-guarded pending buffer that the owner drains on the main thread, so
//     a background thread writing to a stream it kept never touches a widget. The stream holds
//     the channel weakly: once its owner is gone, writes are dropped.
//   - Errors: a SystemExit goes through mcrf::print_console_exception() (inside a frame it is
//     deferred and the frame unwinds, #557; outside one it exits as a top-level sys.exit()). Any
//     other exception sets sys.last_exc (as code.InteractiveInterpreter) and is printed into the
//     channel by traceback.print_exception(colorize=), starting at the user's code. It is never a
//     callback failure (#569).
//   - No Python error is left set on return.
#include "Python.h"
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace mcrf {

// Output of a run, in the order it was written. Thread-safe: write() may come from any thread
// (holding the GIL or not); take() is the owner's, on the main thread.
class ConsoleChannel {
public:
    enum class Stream { Out, Err };
    struct Chunk {
        Stream stream;
        std::string text;   // UTF-8
    };
    void write(Stream s, const std::string& text);
    std::vector<Chunk> take();
    bool empty();

private:
    std::mutex m_;
    std::vector<Chunk> pending_;
};

class PyExec {
public:
    enum class Mode {
        Single,       // the input line: codeop.compile_command(src, filename, "single")
        EvalOrExec,   // the editor, the web REPL: compile "eval", else "exec"
    };
    enum class Result {
        Done,          // ran (or compiled to nothing)
        Incomplete,    // Single only: the statement goes on (`...`)
        Error,         // compiling or running raised; the traceback is in the channel
        ExitDeferred,  // a SystemExit, handed to print_console_exception()
        Refused,       // a run is in progress (code that typed into a tool): nothing ran
    };
    // What a SystemExit does: the engine's (Defer: print_console_exception, #557), or nothing
    // but a report (Report: printed as an error, Result::Error; the web page's REPL panel, which
    // must not end the page's interpreter).
    enum class ExitPolicy { Defer, Report };
    // Run `src` (UTF-8). `filename` names the code in tracebacks; the frames before the first
    // one in `filename` are cut. `colour`: the traceback's colorize= (the streams' isatty() is
    // always False, so pydoc pages into the log; sys.stdin is a ConsoleStdin whose reads raise).
    // Needs the GIL. Never leaves a Python error set.
    static Result run(const std::string& src, Mode mode, const char* filename,
                      const std::shared_ptr<ConsoleChannel>& channel, bool colour,
                      ExitPolicy exit_policy = ExitPolicy::Defer);
    // Whether a run is in progress (the re-entrancy guard).
    static bool running();
    // Whether a run is in progress on the calling thread: the developer console never ends the
    // run (owner decision, #730), so a callback exception its code causes is the console's
    // (McRFPy_API::deferCallbackError / signalCallbackException consult this).
    static bool runningOnThisThread();
    // A ConsoleStream writing to `channel` as `stream`: a new reference, or null with an error.
    static PyObject* makeStream(const std::shared_ptr<ConsoleChannel>& channel, ConsoleChannel::Stream stream);
};

}  // namespace mcrf
