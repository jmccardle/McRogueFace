"""Regression test for #730 (step 4): a click bubbles from its target up to the scene.

A click goes to the topmost drawable that handles clicks (the target), then to each ancestor
that handles clicks, until one returns something truthy (plan section 3.3, rows 10 and 11).
None or False means "not handled, keep going". It used to stop at the deepest handler, whose
return value was ignored.

Also covered:
- falsy and truthy values that are not bools (0, "", [] / 1, "x"), and a subclass method;
- an ancestor with no click handler is skipped, not a stop;
- path validity (review S3): a handler that takes the target out of its parent stops the
  bubble there; one that takes its parent out of the grandparent lets the parent see the
  click but not the grandparent;
- a handler that raised consumes the click (continue mode, review S4);
- an unconsumed click is dropped at the root: a covered sibling never gets it.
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


scene = mcrfpy.Scene("issue730_bubble")
scene.activate()
log = []


def handler(name, ret=None, action=None):
    def on_click(pos, button, state):
        if state == mcrfpy.InputState.PRESSED:
            log.append(name)
            if action:
                action()
        return ret
    return on_click


def build(inner_ret=None, mid_handler=True, mid_ret=None, outer_ret=None, inner_action=None):
    """outer (0,0 300x300) > mid (50,50 200x200) > inner (100,100 50x50), all scene coords."""
    while len(scene.children):
        scene.children.pop()
    log.clear()
    outer = mcrfpy.Frame(pos=(0, 0), size=(300, 300))
    mid = mcrfpy.Frame(pos=(50, 50), size=(200, 200))
    inner = mcrfpy.Frame(pos=(50, 50), size=(50, 50))
    outer.on_click = handler("outer", outer_ret)
    if mid_handler:
        mid.on_click = handler("mid", mid_ret)
    inner.on_click = handler("inner", inner_ret, inner_action)
    outer.children.append(mid)
    mid.children.append(inner)
    scene.children.append(outer)
    return outer, mid, inner


IN_INNER = (110, 110)

# --- None and False bubble; truthy stops --------------------------------------------------
build()
automation.click(IN_INNER)
check(log == ["inner", "mid", "outer"], f"None bubbles to every ancestor (got {log})")

build(inner_ret=False)
automation.click(IN_INNER)
check(log == ["inner", "mid", "outer"], f"False bubbles (got {log})")

build(inner_ret=True)
automation.click(IN_INNER)
check(log == ["inner"], f"True stops at the target (got {log})")

build(mid_ret=True)
automation.click(IN_INNER)
check(log == ["inner", "mid"], f"a truthy ancestor stops the bubble there (got {log})")

for value in (0, "", []):
    build(inner_ret=value)
    automation.click(IN_INNER)
    check(log == ["inner", "mid", "outer"], f"falsy {value!r} bubbles (got {log})")

for value in (1, "x", [0]):
    build(inner_ret=value)
    automation.click(IN_INNER)
    check(log == ["inner"], f"truthy {value!r} consumes (got {log})")

# --- an ancestor with no handler is skipped -------------------------------------------------
build(mid_handler=False)
automation.click(IN_INNER)
check(log == ["inner", "outer"], f"a handler-less ancestor is skipped (got {log})")

# --- a click on the parent outside the child goes to the parent first -------------------------
build()
automation.click((60, 60))
check(log == ["mid", "outer"], f"a click on mid itself starts at mid (got {log})")

# --- subclass methods follow the same rule ----------------------------------------------------


class Stopper(mcrfpy.Frame):
    def on_click(self, pos, button, state):
        if state == mcrfpy.InputState.PRESSED:
            log.append("stopper")
        return True


class Passer(mcrfpy.Frame):
    def on_click(self, pos, button, state):
        if state == mcrfpy.InputState.PRESSED:
            log.append("passer")


for cls, expected in ((Stopper, ["stopper"]), (Passer, ["passer", "mid", "outer"])):
    outer, mid, inner = build()
    mid.children.remove(inner)
    sub = cls(pos=(50, 50), size=(50, 50))
    mid.children.append(sub)
    automation.click(IN_INNER)
    check(log == expected, f"subclass {cls.__name__}: {expected} (got {log})")

# --- path validity (S3) -------------------------------------------------------------------------
holder = {}


def remove_self():
    holder["mid"].children.remove(holder["inner"])


outer, mid, inner = build(inner_action=remove_self)
holder.update(mid=mid, inner=inner)
automation.click(IN_INNER)
check(log == ["inner"], f"the target left its parent: nobody above it is called (got {log})")


def remove_parent():
    holder["outer"].children.remove(holder["mid"])


outer, mid, inner = build(inner_action=remove_parent)
holder.update(outer=outer, mid=mid, inner=inner)
automation.click(IN_INNER)
check(log == ["inner", "mid"],
      f"the parent left the grandparent: the parent is called, the grandparent not (got {log})")

# --- a raising handler consumes (continue mode) -------------------------------------------------
mcrfpy.config.exit_on_exception = False


def boom():
    raise RuntimeError("expected: issue_730 bubble test")


build(inner_action=boom)
real_stderr, sys.stderr = sys.stderr, io.StringIO()
try:
    automation.click(IN_INNER)
finally:
    captured, sys.stderr = sys.stderr.getvalue(), real_stderr
    mcrfpy.config.exit_on_exception = True
check(captured.count("Traceback (most recent call last)") == 1
      and captured.count("RuntimeError: expected: issue_730 bubble test") == 1,
      "continue mode: the raise was reported once, on sys.stderr (%d tracebacks, %d lines)"
      % (captured.count("Traceback (most recent"), captured.count("\n")))
check(log == ["inner"], f"a handler that raised consumes the click (got {log})")

# --- an unconsumed click is dropped at the root; covered siblings never see it ------------------
while len(scene.children):
    scene.children.pop()
log.clear()
below = mcrfpy.Frame(pos=(0, 0), size=(200, 200))
below.on_click = handler("below")
above = mcrfpy.Frame(pos=(0, 0), size=(200, 200))
above.on_click = handler("above")
scene.children.append(below)
scene.children.append(above)
automation.click((50, 50))
check(log == ["above"], f"an unconsumed click does not reach a covered sibling (got {log})")

# --- the arguments are unchanged ----------------------------------------------------------------
while len(scene.children):
    scene.children.pop()
seen = []
f = mcrfpy.Frame(pos=(0, 0), size=(100, 100))
f.on_click = lambda pos, button, state: seen.append((pos, button, state))
scene.children.append(f)
automation.click((10, 20))
check(len(seen) == 2 and isinstance(seen[0][0], mcrfpy.Vector) and
      (seen[0][0].x, seen[0][0].y) == (10.0, 20.0) and
      seen[0][1] == mcrfpy.MouseButton.LEFT and seen[0][2] == mcrfpy.InputState.PRESSED and
      seen[1][2] == mcrfpy.InputState.RELEASED,
      f"(Vector, MouseButton, InputState) for press and release (got {seen})")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
