"""#581: a script that raises at top level must fail the run: exit 1, promptly, never hang.

Before the fix, runScriptSource's failure was discarded (McRFPy_API::executeScript returned
"loaded", not "succeeded"), so:
  * headless --exec: rc 1, but only through the #350 "finished without calling sys.exit()"
    check, after running every later --exec script (a later sys.exit(0) made it rc 0);
  * windowed --exec, a windowed main script, headless --run-forever and a headless main
    script: the engine started its frame loop anyway and ran until killed.
(Callback exceptions are #569's and are gated by issue_569_callback_exception_exit_test.py.)

Now, with mcrfpy.config.exit_on_exception set (the default) and not under -i, a script that
raises (SyntaxError included) ends the run with status 1 before the frame loop starts, and
no later --exec script runs. --continue-after-exceptions keeps its meaning: the traceback is
printed and the run carries on, so later scripts still run.

Each scenario runs in a child engine; the timeout is only a hang detector. A child's stderr is
shown only on failure: the runner treats a traceback in this test's own output as a failure.
"""
import os
import shutil
import subprocess
import sys
import tempfile

# Each child takes about a second; scaled like the runner's own timeout.
DETECTOR_TIMEOUT = 20 * float(os.environ.get("MCRF_TIMEOUT_MULTIPLIER", "1"))
failures = []


def check(cond, msg, detail=""):
    print(("ok: " if cond else "FAIL: ") + msg + ("" if cond else detail))
    if not cond:
        failures.append(msg)


SCRIPTS = {
    "raise": 'import mcrfpy\nprint("BEFORE581", flush=True)\nraise RuntimeError("top581")\n',
    "assert": 'import mcrfpy\nassert False, "assert581"\n',
    "syntax": 'def (:\n',
    # print() without flush: the output must still reach a pipe (stdio flushed on exit)
    "raise_print": 'print("PRINTED581")\nraise RuntimeError("print581")\n',
    "clean": 'import sys\nprint("SECOND RAN", flush=True)\nsys.exit(0)\n',
    "exit3": 'import sys\nsys.exit(3)\n',
    "fall_off": 'import mcrfpy\nprint("FELL OFF", flush=True)\n',
}

SECOND_SCRIPT_GUARD = "mcrogueface: --exec scripts finished without calling sys.exit()"


def run(label, names, args, expect_rc, out_has=(), out_lacks=(), err_has=(), err_lacks=()):
    tmp = tempfile.mkdtemp(prefix="mcrf581_", dir=os.getcwd())
    try:
        paths = []
        for i, name in enumerate(names):
            p = os.path.join(tmp, "s%d_%s.py" % (i, name))
            with open(p, "w") as fh:
                fh.write(SCRIPTS[name])
            paths.append(p)
        try:
            r = subprocess.run([sys.executable] + args(paths), capture_output=True, text=True,
                               timeout=DETECTOR_TIMEOUT, stdin=subprocess.DEVNULL)
        except subprocess.TimeoutExpired:
            check(False, "%s: hung" % label)
            return
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    detail = "\n--- stdout:\n" + r.stdout[-600:] + "\n--- stderr:\n" + r.stderr[-900:]
    check(r.returncode == expect_rc, "%s: exit code %d (got %d)" % (label, expect_rc, r.returncode), detail)
    for m in out_has:
        check(m in r.stdout, "%s: stdout has %r" % (label, m), detail)
    for m in out_lacks:
        check(m not in r.stdout, "%s: stdout lacks %r" % (label, m), detail)
    for m in err_has:
        check(m in r.stderr, "%s: stderr has %r" % (label, m), detail)
    for m in err_lacks:
        check(m not in r.stderr, "%s: stderr lacks %r" % (label, m), detail)


def execs(*flags):
    return lambda paths: list(flags) + [a for p in paths for a in ("--exec", p)]


H = execs("--headless")
W = execs()
FAILED = "mcrogueface: --exec script failed: "

# --- headless --exec ---
run("headless raise", ["raise"], H, 1, out_has=["BEFORE581"],
    err_has=["RuntimeError: top581", FAILED], err_lacks=[SECOND_SCRIPT_GUARD])
run("headless assert", ["assert"], H, 1, err_has=["AssertionError: assert581", FAILED],
    err_lacks=[SECOND_SCRIPT_GUARD])
run("headless SyntaxError", ["syntax"], H, 1, err_has=["SyntaxError", FAILED],
    err_lacks=[SECOND_SCRIPT_GUARD])
run("headless raise, then a clean script", ["raise", "clean"], H, 1,
    out_lacks=["SECOND RAN", "All --exec scripts completed"], err_has=[FAILED])
run("headless --run-forever raise", ["raise"], execs("--headless", "--run-forever"), 1,
    err_has=["RuntimeError: top581", FAILED])
run("headless main script raise", ["raise"], lambda p: ["--headless", p[0]], 1,
    err_has=["RuntimeError: top581"])

# --- continue mode keeps its meaning: printed, the run goes on ---
run("continue: later script runs", ["raise", "clean"], execs("--headless", "--continue-after-exceptions"), 0,
    out_has=["SECOND RAN"], err_has=["RuntimeError: top581"], err_lacks=[FAILED])

# --- unchanged (but see #677 below) ---
run("sys.exit(3) propagates", ["exit3"], H, 3)
# #677 (was #350's error): with nothing pending, falling off the end exits 0, as python does
run("#677: clean headless script falling off the end", ["fall_off"], H, 0,
    out_has=["FELL OFF"], err_lacks=[SECOND_SCRIPT_GUARD])

# --- windowed: these ran the game loop until killed ---
run("windowed raise", ["raise"], W, 1, err_has=["RuntimeError: top581", FAILED])
run("windowed raise, then a clean script", ["raise", "clean"], W, 1, out_lacks=["SECOND RAN"])
run("windowed main script raise", ["raise"], lambda p: [p[0]], 1, err_has=["RuntimeError: top581"])
run("windowed: unflushed print reaches the pipe", ["raise_print"], W, 1, out_has=["PRINTED581"])

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
