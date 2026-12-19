"""#730 (native console, owner decision): the developer console never ends the run.

A callback exception that console code causes is printed in the console's log and the game goes
on, even with mcrfpy.config.exit_on_exception set (the default), whichever binding dispatched the
callback: the TextArea.text setter (on_change), which does not re-raise into its caller, and
automation.click (on_click), which does (#557's synchronous dispatchers: the exception comes out
of the call into the console line, as before). No deferred exit, no latched exit status 1. The
scope is the console run only: the same setter from a Timer callback (the frame loop) still ends
the run with exit status 1 (#569).

Children run headless with the tools enabled; the console log is read through _mcrf_testhooks
(a build with -DMCRF_TEST_HOOKS=ON). The timeout is only a hang detector.
"""
import json
import os
import subprocess
import sys
import tempfile

DETECTOR_TIMEOUT = 30 * float(os.environ.get("MCRF_TIMEOUT_MULTIPLIER", "1"))
failures = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        failures.append(msg)


COMMON = r'''
import json, sys
import _mcrf_testhooks as hooks
import mcrfpy
from mcrfpy import automation
scene = mcrfpy.Scene("cb730")
mcrfpy.current_scene = scene
target = mcrfpy.Frame(pos=(0, 500), size=(200, 200), fill_color=(90, 0, 0, 255))
def boom(pos, button, action):
    raise ValueError("on_click went wrong")
target.on_click = boom
scene.children.append(target)
ta = mcrfpy.TextArea(pos=(400, 0), size=(200, 100))
def bad_change(*a):
    raise KeyError("on_change went wrong")
ta.on_change = bad_change
scene.children.append(ta)
'''

CONSOLE = COMMON + r'''
assert mcrfpy.config.exit_on_exception
mcrfpy.set_dev_console(True)
r = {}
def go(timer, runtime):
    timer.stop()
    automation.keyDown("`"); automation.keyUp("`")          # open the console (focused)
    automation.typewrite("ta.text = 'x'; changed = 1\n")
    automation.typewrite("from mcrfpy import automation as A; A.click((100, 600)); clicked = 1\n")
    automation.keyDown("`"); automation.keyUp("`")          # the click defocused it (D3): focus again
    automation.typewrite("after_click = 2\n")
    r["log"] = hooks.console_state()["console"]["log"]
    import __main__
    r["changed"] = getattr(__main__, "changed", None)
    r["clicked"] = getattr(__main__, "clicked", None)
    r["after"] = getattr(__main__, "after_click", None)
    r["done"] = True
mcrfpy.Timer("go", go, 10)
for _ in range(10):
    mcrfpy.step(0.02)
mcrfpy.step(0.02)                                           # a later frame: nothing pending
print("RESULT " + json.dumps(r), flush=True)
sys.exit(0)
'''

TIMER = COMMON + r'''
def go(timer, runtime):
    timer.stop()
    ta.text = "x"
mcrfpy.Timer("go", go, 10)
try:
    for _ in range(10):
        mcrfpy.step(0.02)
except KeyError:
    print("STEP RAISED", flush=True)
    raise
print("NOT REACHED", flush=True)
sys.exit(0)
'''


def run_child(src, name):
    with tempfile.TemporaryDirectory(prefix="mcrf730_cb_", dir=os.getcwd()) as tmp:
        path = os.path.join(tmp, name)
        with open(path, "w") as fh:
            fh.write(src)
        try:
            return subprocess.run([sys.executable, "--headless", "--exec", path], capture_output=True,
                                  text=True, timeout=DETECTOR_TIMEOUT, cwd=tmp, stdin=subprocess.DEVNULL)
        except subprocess.TimeoutExpired:
            print("FAIL: child hung: " + name)
            sys.exit(1)


p = run_child(CONSOLE, "console_child.py")
lines = [ln for ln in p.stdout.splitlines() if ln.startswith("RESULT ")]
check(p.returncode == 0, f"console child exits 0: rc={p.returncode} stderr tail={p.stderr[-600:]!r}")
check(bool(lines), "console child reported")
if lines:
    r = json.loads(lines[0][len("RESULT "):])
    log = r.get("log", "")
    check(r.get("done"), "the scenario ran to its end (the console line did not unwind the frame)")
    check("ValueError" in log and "on_click went wrong" in log, f"the callback's exception is in the log: {log[-400:]!r}")
    check("KeyError" in log and "on_change went wrong" in log and "bad_change" in log,
          "a non-re-raising dispatcher (TextArea.text): the callback's traceback is in the log")
    check(r.get("changed") == 1, f"the rest of that line ran (the setter does not raise): {r.get('changed')}")
    check("boom" in log, "automation.click: the callback's traceback")
    check(r.get("clicked") is None, f"automation.click re-raised into the line, as before: {r.get('clicked')}")
    check(r.get("after") == 2, f"the next console line ran: {r.get('after')}")

q = run_child(TIMER, "timer_child.py")
check(q.returncode == 1, f"control: the same setter from a Timer callback ends the run with 1: rc={q.returncode}")
check("STEP RAISED" in q.stdout and "NOT REACHED" not in q.stdout, f"control: step() re-raised it: {q.stdout[-300:]!r}")

if failures:
    print(f"FAIL: {len(failures)} check(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
