"""#569: an uncaught exception in a user callback must fail the run, not be printed and swallowed.

A Timer callback that raised printed its traceback, every step() returned normally, and a
script that then called sys.exit(0) exited 0 (a gallery page's broken headless capture passed
as clean). Windowed, run() ended in a hard-coded _Exit(0).

Now, inside a frame and with mcrfpy.config.exit_on_exception set (the default), the exception
is recorded instead of printed, the frame stops, and:
  * step()/advance() re-raise the ORIGINAL exception (its traceback kept, a PEP 678 note
    naming the callback kind added) into the script, which may catch it;
  * the windowed loop prints it once and exits 1;
  * under -i it is printed and the program carries on;
  * a background thread that drives the clock (#411) receives it from its own step();
  * in continue mode (--continue-after-exceptions / exit_on_exception False) nothing changes:
    each traceback is printed and the run goes on.
Outside a frame (a callback fired from the script's own top level) it is printed and the
exit status becomes 1 where the engine decides it (the windowed loop stops).

Each scenario runs in a child engine; the timeout is only a hang detector. A child's stderr
is shown only on failure: the runner treats a traceback in this test's output as a failure.
"""
import os
import shutil
import subprocess
import sys
import tempfile

DETECTOR_TIMEOUT = 300
failures = []


def check(cond, msg, detail=""):
    print(("ok: " if cond else "FAIL: ") + msg + ("" if cond else detail))
    if not cond:
        failures.append(msg)


SCRIPTS = {}

# The issue's repro: the raising timer would fire on every step.
SCRIPTS["step_uncaught"] = r'''
import mcrfpy, sys
plan = [1, 2]; st = {"i": 0}
def cb(t, rt):
    st["i"] += 1
    plan[st["i"]]          # IndexError on the 2nd fire
mcrfpy.Scene("s569").activate()
mcrfpy.Timer("t", cb, 100)
for _ in range(5):
    r = mcrfpy.step(0.1)
    print("STEP RETURNED i=%d" % st["i"], flush=True)
sys.exit(0)
'''

# The script receives the original exception, with the callback's frame and a note.
SCRIPTS["step_caught"] = r'''
import mcrfpy, sys, traceback
def cb(t, rt): raise IndexError("boom569")
mcrfpy.Scene("s569").activate()
mcrfpy.Timer("t", cb, 100, once=True)
try:
    mcrfpy.step(0.2)
    print("STEP RETURNED", flush=True)
except IndexError as e:
    names = [f.name for f in traceback.extract_tb(e.__traceback__)]
    print("CAUGHT %s %s cb_in_tb=%s notes=%r" % (type(e).__name__, e, "cb" in names,
          getattr(e, "__notes__", None)), flush=True)
mcrfpy.step(0.2)   # the exception was handed over: stepping again is normal
print("STEPPED AGAIN", flush=True)
sys.exit(0)
'''

# The frame stops: a second timer due in the same step does not run.
SCRIPTS["frame_stops"] = r'''
import mcrfpy, sys
ran = []
def first(t, rt): raise ValueError("first569")
def second(t, rt): ran.append(1)
mcrfpy.Timer("a", first, 10, once=True)
mcrfpy.Timer("b", second, 10, once=True)
try:
    mcrfpy.step(0.1)
    print("STEP RETURNED", flush=True)
except ValueError:
    print("CAUGHT second_ran=%d" % len(ran), flush=True)
sys.exit(0)
'''

SCRIPTS["advance"] = r'''
import mcrfpy, sys
n = [0]
def cb(t, rt):
    n[0] += 1
    raise KeyError("adv569")
mcrfpy.Timer("a", cb, 10)
try:
    mcrfpy.advance(1000)
    print("ADVANCE RETURNED", flush=True)
except KeyError:
    print("CAUGHT fires=%d" % n[0], flush=True)
sys.exit(0)
'''

SCRIPTS["anim"] = r'''
import mcrfpy, sys
scene = mcrfpy.Scene("a569"); mcrfpy.current_scene = scene
f = mcrfpy.Frame(pos=(0, 0), size=(10, 10)); scene.children.append(f)
def done(t, p, v): raise RuntimeError("anim569")
f.animate("x", 5.0, 0.01, mcrfpy.Easing.LINEAR, callback=done)
try:
    mcrfpy.step(0.1)
    print("STEP RETURNED", flush=True)
except RuntimeError as e:
    print("CAUGHT %s notes=%r" % (e, getattr(e, "__notes__", None)), flush=True)
sys.exit(0)
'''

# A scene on_key handler, dispatched by automation inside a timer callback: the exception
# comes out of automation.keyDown() into the timer callback, and then out of step().
SCRIPTS["on_key"] = r'''
import mcrfpy, sys
from mcrfpy import automation
scene = mcrfpy.Scene("k569"); mcrfpy.current_scene = scene
def on_key(key, action): raise LookupError("key569")
scene.on_key = on_key
after = []
def cb(t, rt):
    automation.keyDown("a")
    after.append(1)
mcrfpy.Timer("t", cb, 10, once=True)
try:
    mcrfpy.step(0.1)
    print("STEP RETURNED", flush=True)
except LookupError as e:
    print("CAUGHT %s after=%d notes=%r" % (e, len(after), getattr(e, "__notes__", None)), flush=True)
sys.exit(0)
'''

# An entity behaviour callback fired by Grid.step() inside a timer callback.
SCRIPTS["grid"] = r'''
import mcrfpy, sys
grid = mcrfpy.Grid(grid_size=(8, 8), pos=(0, 0), size=(100, 100), texture=mcrfpy.default_texture)
scene = mcrfpy.Scene("g569"); mcrfpy.current_scene = scene; scene.children.append(grid)
seen = []
def on_step(trigger, data):
    seen.append(1)
    raise ArithmeticError("grid569")
for i in range(3):
    e = mcrfpy.Entity(grid_pos=(0, i), grid=grid)
    e.step = on_step
    e.set_behavior(mcrfpy.Behavior.WAYPOINT, waypoints=[(1, i)], turns=1)
def cb(t, rt):
    grid.step()
mcrfpy.Timer("t", cb, 10, once=True)
try:
    mcrfpy.step(0.1)
    print("STEP RETURNED", flush=True)
except ArithmeticError as e:
    print("CAUGHT %s entity_callbacks=%d" % (e, len(seen)), flush=True)
sys.exit(0)
'''

# A Scene subclass update(), dispatched by the windowed frame loop.
SCRIPTS["update_windowed"] = r'''
import mcrfpy, sys
class S(mcrfpy.Scene):
    def update(self, dt): raise IndexError("update569")
S("u569").activate()
'''

# Continue mode: printed every time, never raised, the script decides the exit code.
SCRIPTS["continue"] = r'''
import mcrfpy, sys
if CONFIG_OFF:
    mcrfpy.config.exit_on_exception = False
def cb(t, rt): raise IndexError("cont569")
mcrfpy.Timer("t", cb, 100)
for _ in range(4):
    mcrfpy.step(0.1)
    print("STEP RETURNED", flush=True)
sys.exit(0)
'''

# Windowed: a raising timer stops the loop (the later timer never fires) and exits 1.
SCRIPTS["windowed"] = r'''
import mcrfpy, sys
mcrfpy.Scene("w569").activate()
def bad(t, rt): raise IndexError("win569")
def done(t, rt):
    print("DONE FIRED", flush=True)
    sys.exit(0)
mcrfpy.Timer("bad", bad, 50, once=True)
mcrfpy.Timer("done", done, 400, once=True)
'''

# Windowed, outside a frame: the script's own activate() runs on_enter, which raises. It is
# printed (nothing to raise to: activate() is not in a frame), and the run fails.
SCRIPTS["windowed_outside_frame"] = r'''
import mcrfpy, sys
class S(mcrfpy.Scene):
    def on_enter(self): raise IndexError("enter569")
S("o569").activate()
print("ACTIVATE RETURNED", flush=True)
def done(t, rt):
    print("DONE FIRED", flush=True)
    sys.exit(0)
mcrfpy.Timer("done", done, 400, once=True)
'''

# -i: printed, and the program carries on (the second timer runs and quits normally).
SCRIPTS["inspect"] = r'''
import mcrfpy, sys
mcrfpy.Scene("i569").activate()
def first(t, rt): raise IndexError("insp569")
def second(t, rt):
    t.stop()
    print("SECOND", flush=True)
    mcrfpy.exit()
mcrfpy.Timer("a", first, 1, once=True)
mcrfpy.Timer("b", second, 30)
'''

# #411: a background thread that drives the clock gets the exception from its own step().
SCRIPTS["bg_owner"] = r'''
import mcrfpy, sys, threading
res = []
def cb(t, rt): raise IndexError("bg569")
mcrfpy.Timer("t", cb, 10, once=True)
def worker():
    try:
        mcrfpy.step(0.1)
        res.append("returned")
    except IndexError as e:
        res.append("raised %s" % e)
th = threading.Thread(target=worker)
th.start(); th.join()
print("BG %s" % res, flush=True)
sys.exit(0)
'''


def run(label, name, args, expect_rc, out_has=(), out_lacks=(), err_has=(), err_lacks=(),
        tracebacks=None, prefix=""):
    tmp = tempfile.mkdtemp(prefix="mcrf569_", dir=os.getcwd())
    try:
        path = os.path.join(tmp, "child.py")
        with open(path, "w") as fh:
            fh.write(prefix + SCRIPTS[name])
        try:
            r = subprocess.run([sys.executable] + args(path), capture_output=True, text=True,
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
    if tracebacks is not None:
        n = r.stderr.count("Traceback (most recent call last)")
        check(n == tracebacks, "%s: %d traceback(s) printed (got %d)" % (label, tracebacks, n), detail)


HEADLESS = lambda path: ["--headless", "--exec", path]
NOTE = "raised in a Timer callback run by the engine"

# --- headless, step()/advance() ---
run("uncaught in step()", "step_uncaught", HEADLESS, 1,
    out_has=["STEP RETURNED i=1"], out_lacks=["i=2"],
    err_has=["IndexError: list index out of range", NOTE, 'plan[st["i"]]'],
    err_lacks=["Timer callback raised an exception"], tracebacks=1)
run("uncaught in step(), -c", "step_uncaught", lambda p: ["--headless", "-c", open(p).read()], 1,
    out_lacks=["i=2"], err_has=["IndexError"], tracebacks=1)
run("caught from step()", "step_caught", HEADLESS, 0,
    out_has=["CAUGHT IndexError boom569 cb_in_tb=True notes=['%s']" % NOTE, "STEPPED AGAIN"],
    out_lacks=["STEP RETURNED"], tracebacks=0)
run("frame stops", "frame_stops", HEADLESS, 0, out_has=["CAUGHT second_ran=0"], tracebacks=0)
run("advance()", "advance", HEADLESS, 0, out_has=["CAUGHT fires=1"], tracebacks=0)
run("animation callback", "anim", HEADLESS, 0,
    out_has=["CAUGHT anim569 notes=['raised in an Animation callback run by the engine']"], tracebacks=0)
run("scene on_key via automation", "on_key", HEADLESS, 0,
    out_has=["CAUGHT key569 after=0"], out_lacks=["STEP RETURNED"], tracebacks=0)
run("grid entity callback via Grid.step", "grid", HEADLESS, 0,
    out_has=["CAUGHT grid569 entity_callbacks=1"], tracebacks=0)
run("background clock owner", "bg_owner", HEADLESS, 0, out_has=["BG ['raised bg569']"], tracebacks=0)

# --- continue mode: unchanged ---
run("continue flag", "continue", lambda p: ["--headless", "--continue-after-exceptions", "--exec", p], 0,
    out_has=["STEP RETURNED"] , tracebacks=4, prefix="CONFIG_OFF = False\n")
run("continue via config", "continue", HEADLESS, 0, tracebacks=4, prefix="CONFIG_OFF = True\n")

# --- windowed ---
run("windowed --exec", "windowed", lambda p: ["--exec", p], 1,
    out_lacks=["DONE FIRED"], err_has=["IndexError: win569", NOTE], tracebacks=1)
run("windowed main script", "windowed", lambda p: [p], 1,
    out_lacks=["DONE FIRED"], err_has=["IndexError: win569"], tracebacks=1)
run("windowed scene update", "update_windowed", lambda p: ["--exec", p], 1,
    err_has=["IndexError: update569", "raised in a Scene update callback"], tracebacks=1)
run("windowed outside a frame", "windowed_outside_frame", lambda p: ["--exec", p], 1,
    out_has=["ACTIVATE RETURNED"], out_lacks=["DONE FIRED"], err_has=["IndexError: enter569"],
    tracebacks=1)
run("inspect mode (-i) windowed", "inspect", lambda p: ["-i", p], 0,
    out_has=["SECOND"], err_has=["IndexError: insp569"])

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
