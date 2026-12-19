"""#730 (native console, commit 1): mcrf::PyExec, the executor behind the developer tools.

Driven through _mcrf_testhooks.console_exec(src, mode, colour) -> {"result", "out", "err",
"chunks"} (a build with -DMCRF_TEST_HOOKS=ON). Compile once, run once; `_` through
sys.displayhook; codeop's incomplete statements; streams restored on every path; coloured
tracebacks starting at the user's code; nothing added to __main__; no Python error left set;
a SystemExit deferred inside a frame (#557).
"""
import sys

import __main__
import _mcrf_testhooks
import mcrfpy

errors = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


run = _mcrf_testhooks.console_exec
real_out, real_err = sys.stdout, sys.stderr
before = set(vars(__main__))

# ---- compile once, run once ---------------------------------------------------------------------
__main__.n = 0
r = run("(n := n + 1, 1/0)", "single")
check(r["result"] == "error", f"a raising expression is an error: {r['result']}")
check(__main__.n == 1, f"its side effect ran once (row 33): n == {__main__.n}")
check("ZeroDivisionError" in r["err"], "the traceback names the exception")
# (Messages never quote the traceback's first line: the suite runner fails any output holding it.)
check(r["err"].splitlines()[0].startswith("Traceback"), f"a traceback: {len(r['err'].splitlines())} lines")
check('File "<console>"' in r["err"].splitlines()[1], f"the first frame is the user's code: {r['err'].splitlines()[1:]!r}")
check("codeop" not in r["err"] and "PyExec" not in r["err"], "no executor frames")

r = run("6*7", "single")
check(r["result"] == "done" and r["out"] == "42\n", f"an expression shows its repr: {r}")
import builtins
check(getattr(builtins, "_", None) == 42, "`_` holds the last value")
r = run("x = 6*7", "single")
check(r["result"] == "done" and r["out"] == "" and __main__.x == 42, f"a statement runs in __main__: {r}")

# EvalOrExec (the editor, the web REPL): an expression is shown, statements run, each once.
__main__.m = 0
r = run("m += 1\nm += 1", "eval_or_exec")
check(r["result"] == "done" and __main__.m == 2, f"eval_or_exec runs statements once: {r} m={__main__.m}")
r = run("m * 10", "eval_or_exec")
check(r["out"] == "20\n", f"eval_or_exec shows an expression's value: {r}")
r = run("None", "eval_or_exec")
check(r["out"] == "", "None is not shown")

# ---- incomplete statements (codeop) ---------------------------------------------------------
r = run("def f():", "single")
check(r["result"] == "incomplete", f"a block header is incomplete: {r['result']}")
r = run("def f():\n    return 5", "single")
check(r["result"] == "incomplete", "the block goes on until an empty line")
r = run("def f():\n    return 5\n", "single")
check(r["result"] == "done" and __main__.f() == 5, f"an empty line ends it: {r}")
r = run("1 +", "single")
check(r["result"] == "error" and "SyntaxError" in r["err"], f"a syntax error is reported: {r}")
check("Traceback" not in r["err"], "a syntax error shows no executor traceback")

# ---- output in order, stderr apart ---------------------------------------------------------
r = run("import sys; print('a'); print('b', file=sys.stderr); print('c')", "single")
check(r["chunks"] == [("out", "a\n"), ("err", "b\n"), ("out", "c\n")], f"chunks in order: {r['chunks']}")

# ---- streams restored ---------------------------------------------------------------------
check(sys.stdout is real_out and sys.stderr is real_err, "streams restored after runs and errors")
r = run("import sys, io; sys.stdout = io.StringIO()", "single")
check(sys.stdout is not real_out and isinstance(sys.stdout, __import__("io").StringIO),
      "code that set its own sys.stdout keeps it (REPL semantics)")
check(sys.stderr is real_err, "the other stream is restored")
sys.stdout = real_out
r = run("import sys; s = sys.stdout; print(s.isatty(), s.encoding, s.errors, s.writable())", "single", True)
check(r["out"] == "False utf-8 backslashreplace True\n", f"stream attributes, colour on: {r['out']!r}")
r = run("import sys; print(sys.stdout.isatty())", "single", False)
check(r["out"] == "False\n", "isatty() is False with colour off too")
r = run("import sys; sys.stdout.writelines(['a', 'b\\n'])", "single")
check(r["out"] == "ab\n", f"writelines(): {r}")


# ---- no terminal: help() pages into the log, input() raises (never blocks on the real stdin) ----
class FakeTTY:
    """A stdin that claims to be a terminal and must never be read."""

    def isatty(self):
        return True

    def readline(self, *a):
        raise AssertionError("the console read the real stdin")

    read = readline


real_in = sys.stdin
fake_in = sys.stdin = FakeTTY()
r = run("import pydoc; print(pydoc.getpager() is pydoc.plain_pager)", "single", True)
check(r["out"] == "True\n", f"pydoc pages with the plain pager during a run (no less on the terminal): {r}")
plain = r["out"] == "True\n"
# (help() only once the pager is the plain one: another would page on the terminal and block)
r = run("help(len)", "single", True) if plain else {"result": "skipped", "out": ""}
check(r["result"] == "done" and "len(" in r["out"], f"help() text lands in the console's output: {r['result']} {r['out'][:60]!r}")
r = run("input('? ')", "single", False)
check(r["result"] == "error" and "RuntimeError" in r["err"] and "not available in the developer console" in r["err"],
      f"input() raises a clear error: {r['result']} {r['err'].splitlines()[-1:]}")
check("AssertionError" not in r["err"], "the real stdin was never read")
r = run("import sys; print(sys.stdin.isatty(), sys.stdin.readable())", "single", True)
check(r["out"] == "False True\n", f"the console's stdin is no terminal: {r}")
check(sys.stdin is fake_in, "sys.stdin restored after the runs")
r = run("import sys, io; sys.stdin = io.StringIO('typed\\n')", "single")
check(isinstance(sys.stdin, __import__("io").StringIO), "code that set its own sys.stdin keeps it")
sys.stdin = real_in
r = run("import sys, io\ntry:\n    sys.stdout.fileno()\nexcept io.UnsupportedOperation:\n    print('ok')\n", "eval_or_exec")
check(r["out"] == "ok\n", f"fileno() raises io.UnsupportedOperation: {r}")

# ---- colour -------------------------------------------------------------------------------------
r = run("1/0", "single", True)
check("\x1b[" in r["err"], "colour on: the traceback carries SGR")
r = run("1/0", "single", False)
check("\x1b[" not in r["err"], "colour off: plain")
check(type(sys.last_exc) is ZeroDivisionError, "sys.last_exc is set")

# ---- a raising __repr__ in the displayhook and a failing formatter -------------------------------
r = run("class R:\n    def __repr__(self): raise ValueError('nope')\n", "single")
r = run("R()", "single")
check(r["result"] == "error" and "ValueError" in r["err"], f"a raising repr is an error: {r['result']} {r['err'].splitlines()[-1:]}")

# ---- a callback exception the code causes, outside a frame: printed into the console (#730) ----
_ta = mcrfpy.TextArea(pos=(0, 0), size=(100, 50))
def _bad_change(*a):
    raise KeyError("on_change raised")
_ta.on_change = _bad_change
__main__._ta = _ta
r = run("_ta.text = 'x'; print('went on')", "single")
check("went on" in r["out"] and "on_change raised" in r["err"], f"the callback's exception is the console's: {r['out']!r} {r['err'][-80:]!r}")
del __main__._ta

# ---- the re-entrancy guard --------------------------------------------------------------------
r = run("import _mcrf_testhooks; print(_mcrf_testhooks.console_exec('1', 'single')['result'])", "single")
check(r["out"] == "refused\n", f"a nested run is refused: {r}")

# ---- __main__ untouched ---------------------------------------------------------------------
# (this script is __main__ too: its own names, and what the console code bound)
added = set(vars(__main__)) - before - {"n", "x", "m", "f", "R", "_", "io", "s", "sys", "pydoc"} - {
    "before", "builtins", "r", "plain", "_bad_change", "FakeTTY", "real_in", "fake_in"}
check(not added, f"nothing else added to __main__: {sorted(added)}")

# ---- SystemExit inside a frame: deferred, re-raised by step() (#557) ----------------------------
seen = []


def fire(timer, runtime):
    timer.stop()
    seen.append(run("import sys; sys.exit(3)", "single")["result"])
    seen.append("after")   # the callback finishes; the frame unwinds


t = mcrfpy.Timer("t730_exec_exit", fire, 10)
code = None
try:
    for _ in range(5):
        mcrfpy.step(0.02)
except SystemExit as e:
    code = e.code
check(seen == ["exit", "after"], f"sys.exit typed at the console is deferred in a frame: {seen}")
check(code == 3, f"step() re-raises it with its code: {code}")

if errors:
    print(f"FAIL: {len(errors)} check(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
