"""#591: window.on_focus / window.on_unfocus callbacks and window.focused.

The engine had no window focus event, so nothing could call TerminalLayer.focus() and a game
could not pause when the player alt-tabbed away. Now:
  * window.on_focus / window.on_unfocus: a callable taking no arguments, or None; anything
    else raises TypeError, and deleting the attribute raises AttributeError;
  * each fires once per change of focus (a second LostFocus while unfocused fires nothing);
  * window.focused (bool, read-only) follows the event stream; headless starts focused;
  * automation.loseFocus() / automation.gainFocus() inject the two events;
  * a callback that raises follows the #569 rules: inside a frame the original exception
    comes out of step() with a note naming the callback; outside a frame it is printed
    and the run's exit status becomes 1 (checked windowed, so it needs a display).
The raising cases run in child engines, so this test's own output carries no traceback.
"""
import subprocess
import sys
import tempfile
import os

import mcrfpy
from mcrfpy import automation

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


win = mcrfpy.window
mcrfpy.current_scene = mcrfpy.Scene("focus591")

# --- defaults and validation ----------------------------------------------------------
check(win.on_focus is None and win.on_unfocus is None, "both callbacks default to None")
check(win.focused is True, "headless starts focused")
try:
    win.focused = False
    check(False, "focused is read-only")
except AttributeError:
    check(True, "focused is read-only")

for bad in (1, "fn", object()):
    for name in ("on_focus", "on_unfocus"):
        try:
            setattr(win, name, bad)
            check(False, f"{name} = {bad!r} raises TypeError")
        except TypeError:
            check(True, f"{name} = {bad!r} raises TypeError")
for name in ("on_focus", "on_unfocus"):
    try:
        delattr(win, name)
        check(False, f"del window.{name} raises AttributeError")
    except AttributeError:
        check(True, f"del window.{name} raises AttributeError")

# --- delivery ---------------------------------------------------------------------------
events = []
def on_focus():
    events.append(("focus", win.focused))
def on_unfocus():
    events.append(("unfocus", win.focused))
win.on_focus = on_focus
win.on_unfocus = on_unfocus
check(win.on_focus is on_focus and win.on_unfocus is on_unfocus, "getters return the callables")

automation.loseFocus()
check(events == [("unfocus", False)], f"loseFocus fires on_unfocus once, focused already False: {events}")
check(win.focused is False, "focused is False after loseFocus")
automation.loseFocus()
check(events == [("unfocus", False)], f"a second loseFocus is not a change and fires nothing: {events}")
automation.gainFocus()
check(events == [("unfocus", False), ("focus", True)], f"gainFocus fires on_focus once: {events}")
check(win.focused is True, "focused is True after gainFocus")
automation.gainFocus()
check(len(events) == 2, "a second gainFocus fires nothing")

# Inside a frame (a timer callback injecting the events) as well.
def tick(t, rt):
    automation.loseFocus()
    automation.gainFocus()
mcrfpy.Timer("t591", tick, 10, once=True)
mcrfpy.step(0.1)
check(events[2:] == [("unfocus", False), ("focus", True)], f"delivered inside a frame: {events[2:]}")

# None turns a callback off; focused still follows the events.
win.on_focus = None
win.on_unfocus = None
automation.loseFocus()
check(len(events) == 4 and win.focused is False, "None: nothing fires, focused still follows")
automation.gainFocus()
check(win.focused is True, "focused back to True")

# A callback that replaces itself while running is kept alive for the call.
def make_replacer():
    def replacer():                   # held only by the slot: dropped by its own setter call
        win.on_unfocus = None
        events.append("replaced")
    return replacer
win.on_unfocus = make_replacer()
automation.loseFocus()
check(events[-1] == "replaced" and win.on_unfocus is None, "a callback may replace itself")
automation.gainFocus()

# Held keys are still forgotten on focus loss (#549) with a callback set.
win.on_unfocus = lambda: None
automation.keyDown("a")
automation.loseFocus()
automation.gainFocus()
reps = []
mcrfpy.current_scene.on_key = lambda k, s: reps.append(s)
automation.keyDown("a")
check(reps == [mcrfpy.InputState.PRESSED], f"#549: after focus loss a press is PRESSED, not REPEATED: {reps}")
automation.keyUp("a")
win.on_unfocus = None

# --- #569: a callback that raises ---------------------------------------------------------
CHILD_IN_FRAME = r'''
import mcrfpy, sys
from mcrfpy import automation
mcrfpy.current_scene = mcrfpy.Scene("c591")
def bad(): raise LookupError("unfocus591")
mcrfpy.window.on_unfocus = bad
after = []
def cb(t, rt):
    automation.loseFocus()
    after.append(1)
mcrfpy.Timer("t", cb, 10, once=True)
try:
    mcrfpy.step(0.1)
    print("STEP RETURNED", flush=True)
except LookupError as e:
    print("CAUGHT %s notes=%r focused=%r" % (e, getattr(e, "__notes__", None), mcrfpy.window.focused), flush=True)
sys.exit(0)
'''

CHILD_OUT_OF_FRAME = r'''
import mcrfpy, sys
from mcrfpy import automation
mcrfpy.current_scene = mcrfpy.Scene("c591")
def bad(): raise LookupError("focus591")
mcrfpy.window.on_focus = bad
automation.loseFocus()
automation.gainFocus()
print("AFTER focused=%r" % mcrfpy.window.focused, flush=True)
def done(t, rt):
    print("DONE FIRED", flush=True)
    sys.exit(0)
mcrfpy.Timer("done", done, 400, once=True)
'''


def run_child(src, windowed=False):
    with tempfile.TemporaryDirectory() as d:
        path = os.path.join(d, "child.py")
        with open(path, "w") as f:
            f.write(src)
        return subprocess.run([sys.executable] + ([] if windowed else ["--headless"]) + ["--exec", path], capture_output=True,
                              text=True, timeout=120, stdin=subprocess.DEVNULL)


r = run_child(CHILD_IN_FRAME)
ok = (r.returncode == 0 and "CAUGHT unfocus591" in r.stdout and "Window.on_unfocus" in r.stdout
      and "focused=False" in r.stdout and "STEP RETURNED" not in r.stdout)
check(ok, "in a frame: the exception comes out of step() with a note naming Window.on_unfocus")
if not ok:
    print("  rc=%d\n  stdout=%r\n  stderr=%r" % (r.returncode, r.stdout, r.stderr[-1500:]))

# Windowed, as #569's own out-of-frame case: there the loop stops at its next frame end.
r = run_child(CHILD_OUT_OF_FRAME, windowed=True)
ok = (r.returncode == 1 and "AFTER focused=True" in r.stdout and "DONE FIRED" not in r.stdout
      and "Window.on_focus callback raised an exception" in r.stderr and "focus591" in r.stderr)
check(ok, "outside a frame: printed with its header, the run exits 1")
if not ok:
    print("  rc=%d\n  stdout=%r\n  stderr=%r" % (r.returncode, r.stdout, r.stderr[-1500:]))

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
