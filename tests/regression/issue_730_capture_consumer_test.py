"""Regression test for #730 (step 4): the mouse capture goes to the handler that consumed the press.

Plan 4.5, row 13: a press captures the mouse (#590) only for the drawable whose handler
returned truthy for it; if nobody consumes the press there is no capture, and the later
release is an ordinary click event, hit-tested where it happens and bubbled. It used to be
the hit target of the press, whatever its handler returned.

Also covered:
- the consumer is an ancestor: it holds the capture, and the target does not get the release;
- a handler that raised takes no capture (continue mode);
- review S2: a release injected inside the press handler ends the provisional capture, and
  the outer dispatch does not re-create it for an ancestor that consumes the press later.
"""
import io
import sys
import mcrfpy
from mcrfpy import automation

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


P = mcrfpy.InputState.PRESSED
R = mcrfpy.InputState.RELEASED
scene = mcrfpy.Scene("issue730_capture")
scene.activate()
log = []
IN_A, IN_B, NOWHERE = (60, 60), (320, 80), (600, 500)


def reset():
    while len(scene.children):
        scene.children.pop()
    log.clear()


def recorder(name, press_ret=None, release_ret=None, on_press=None):
    def on_click(pos, button, state):
        log.append((name, state))
        if state == P:
            if on_press:
                on_press()
            return press_ret
        return release_ret
    return on_click


def two(a_press=None, b_press=None):
    reset()
    a = mcrfpy.Frame(pos=(50, 50), size=(100, 100))
    b = mcrfpy.Frame(pos=(300, 50), size=(100, 100))
    a.on_click = recorder("a", a_press)
    b.on_click = recorder("b", b_press)
    scene.children.append(a)
    scene.children.append(b)
    return a, b


# --- an unconsumed press captures nothing ----------------------------------------------------------
a, b = two()
automation.mouseDown(IN_A)
check(mcrfpy.mouse.capture is None, "a press nobody consumed captures nothing")
automation.mouseUp(IN_B)
check(log == [("a", P), ("b", R)],
      f"its release is hit-tested where it happens (got {log})")

a, b = two(a_press=False)
automation.mouseDown(IN_A)
check(mcrfpy.mouse.capture is None, "False does not capture")
automation.mouseUp(IN_A)

# --- a consumed press captures ----------------------------------------------------------------------
a, b = two(a_press=True)
automation.mouseDown(IN_A)
check(mcrfpy.mouse.capture is a, "a truthy press return captures")
automation.mouseUp(IN_B)
check(log == [("a", P), ("a", R)], f"the release elsewhere goes to the consumer (got {log})")
check(mcrfpy.mouse.capture is None, "the release ends the capture")

# --- the consumer is an ancestor ----------------------------------------------------------------------
reset()
parent = mcrfpy.Frame(pos=(0, 0), size=(200, 200))
child = mcrfpy.Frame(pos=(50, 50), size=(50, 50))
parent.on_click = recorder("parent", True)
child.on_click = recorder("child")
parent.children.append(child)
scene.children.append(parent)
other = mcrfpy.Frame(pos=(300, 300), size=(50, 50))
other.on_click = recorder("other", True, True)
scene.children.append(other)
automation.mouseDown((60, 60))
check(mcrfpy.mouse.capture is parent, "the ancestor that consumed the press holds the capture")
automation.mouseUp((310, 310))
check(log == [("child", P), ("parent", P), ("parent", R)],
      f"the release goes to the consumer only, not the target nor what is under it (got {log})")

# --- a raising press handler takes no capture -----------------------------------------------------------
def boom():
    raise RuntimeError("expected: issue_730 capture test")


reset()
a = mcrfpy.Frame(pos=(50, 50), size=(100, 100))
a.on_click = recorder("a", True, on_press=boom)
scene.children.append(a)
mcrfpy.config.exit_on_exception = False
real_stderr, sys.stderr = sys.stderr, io.StringIO()
try:
    automation.mouseDown(IN_A)
finally:
    captured, sys.stderr = sys.stderr.getvalue(), real_stderr
    mcrfpy.config.exit_on_exception = True
check(captured.count("Traceback (most recent call last)") == 1
      and captured.count("RuntimeError: expected: issue_730 capture test") == 1,
      "continue mode: the raise was reported once, on sys.stderr (%d tracebacks, %d lines)"
      % (captured.count("Traceback (most recent"), captured.count("\n")))
check(mcrfpy.mouse.capture is None, "a press handler that raised takes no capture")
automation.mouseUp(IN_A)

# --- S2: a release injected inside the press handler ----------------------------------------------------
reset()
parent = mcrfpy.Frame(pos=(0, 0), size=(200, 200))
child = mcrfpy.Frame(pos=(50, 50), size=(50, 50))
parent.on_click = recorder("parent", True)
child.on_click = recorder("child", None, on_press=lambda: automation.mouseUp((60, 60)))
parent.children.append(child)
scene.children.append(parent)
automation.mouseDown((60, 60))
check(log == [("child", P), ("child", R), ("parent", P)],
      f"the nested release reaches the provisional holder; the press then bubbles (got {log})")
check(mcrfpy.mouse.capture is None,
      "the press was already released: the ancestor's truthy return does not re-create the capture")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
