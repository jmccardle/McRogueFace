"""#749: Panel.on_resize(size), fired once per actual change of the panel's (expanded) size.

Fired by: assigning size / w / h / expanded_size, a drag of the resize grip, a re-fit
(panel_refit_test.py). Not fired by the constructor, by an assignment of the same size, or by
minimizing / restoring (on_minimize reports those). A Python subclass's on_resize method is
called too; an instance's property wins over it. A raise inside a frame is re-raised from
step() (#569). The callback is reported to the cycle collector (#441).
"""
import gc
import sys
import weakref

import mcrfpy
from mcrfpy import automation

errors = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


scene = mcrfpy.Scene("t749_on_resize")
mcrfpy.current_scene = scene

got = []
p = mcrfpy.Panel(pos=(100, 100), size=(300, 200), title="P", resizable=True,
                 on_resize=lambda size: got.append((type(size).__name__, size.x, size.y)))
scene.children.append(p)
check(got == [], f"the constructor does not fire on_resize: {got}")
check(p.on_resize is not None and callable(p.on_resize), "on_resize reads back")

p.size = (320, 210)
check(got == [("Vector", 320.0, 210.0)], f"size assignment fires once with a Vector: {got}")
got.clear()
p.size = (320, 210)
check(got == [], f"assigning the same size does not fire: {got}")
p.w = 330
check(got == [("Vector", 330.0, 210.0)], f"w assignment fires: {got}")
got.clear()
p.h = 220
check(got == [("Vector", 330.0, 220.0)], f"h assignment fires: {got}")
got.clear()
p.expanded_size = (340, 230)
check(got == [("Vector", 340.0, 230.0)], f"expanded_size assignment fires: {got}")
got.clear()

# Minimize / restore change the drawn size, not the panel's size: on_minimize reports them.
p.minimized = True
p.minimized = False
check(got == [], f"minimize and restore do not fire on_resize: {got}")
# A size assigned while minimized is the expanded size: it fires.
p.minimized = True
p.size = (350, 240)
check(got == [("Vector", 350.0, 240.0)] and p.expanded_size.y == 240,
      f"a size assigned while minimized fires with the expanded size: {got}")
p.minimized = False
got.clear()

# Theme / font changes relayout but keep the size.
p.font_size = 20
p.font_size = None
check(got == [], f"a relayout at the same size does not fire: {got}")

# The grip drag: one call per step that changes the size.
grip = (p.x + p.w - 3, p.y + p.h - 3)
automation.mouseDown(grip)
automation.moveTo((grip[0] + 10, grip[1] + 5))
automation.moveTo((grip[0] + 10, grip[1] + 5))      # no change: no call
automation.moveTo((grip[0] + 30, grip[1] + 25))
automation.mouseUp()
check(got == [("Vector", 360.0, 245.0), ("Vector", 380.0, 265.0)],
      f"a grip drag fires once per size change: {got}")
got.clear()

# None clears it.
p.on_resize = None
p.size = (300, 200)
check(got == [] and p.on_resize is None, "on_resize = None stops the calls")
try:
    p.on_resize = 5
    check(False, "a non-callable on_resize raises TypeError")
except TypeError:
    check(True, "a non-callable on_resize raises TypeError")


# ---- a Python subclass's method ---------------------------------------------------------------
class Sized(mcrfpy.Panel):
    def __init__(self, **kw):
        self.calls = []
        super().__init__(**kw)

    def on_resize(self, size):
        self.calls.append((size.x, size.y))
        # lay out the content: the subclass use the issue names
        self.label.w = size.x - 8


s = Sized(pos=(10, 10), size=(200, 150), title="S")
s.label = mcrfpy.Frame(pos=(4, 4), size=(192, 20), parent=s.content)
scene.children.append(s)
check(s.calls == [], f"subclass: the constructor does not call the method: {s.calls}")
s.size = (240, 160)
check(s.calls == [(240.0, 160.0)] and s.label.w == 232, f"subclass: its on_resize method runs: {s.calls}")
inst = []
s.on_resize = lambda size: inst.append(size.x)
s.size = (250, 160)
check(inst == [250.0] and s.calls == [(240.0, 160.0)], "subclass: an instance's on_resize wins over the method")
del s.on_resize
s.size = (260, 160)
check(s.calls[-1] == (260.0, 160.0), f"subclass: deleting the instance's attribute restores the method: {s.calls}")


# ---- a raise inside a frame: step() re-raises the original (#569) -----------------------------
class Boom(Exception):
    pass


def boom(size):
    raise Boom("on_resize raised")


p.on_resize = boom
ran = []


def tick(timer, rt):
    ran.append(1)
    p.size = (310, 205)
    ran.append(2)   # the setter returns; the frame stops at its checkpoint


t = mcrfpy.Timer("t749_boom", tick, 10)
raised = None
try:
    for _ in range(5):
        mcrfpy.step(0.02)
except Boom as e:
    raised = e
t.stop()
check(isinstance(raised, Boom), f"a raise in on_resize inside a frame is re-raised from step(): {raised!r}")
check(p.expanded_size.x == 310, "the size changed before the callback ran")
p.on_resize = None


# ---- GC: a cycle through on_resize is collected (#441) ----------------------------------------
def make_cycle():
    q = mcrfpy.Panel(pos=(0, 0), size=(100, 80))
    q.on_resize = lambda size, q=q: q
    return weakref.ref(q)


ref = make_cycle()
gc.collect()
check(ref() is None, "a Panel whose on_resize refers to it is collected")

if errors:
    print(f"FAIL: {len(errors)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
