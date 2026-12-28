"""Regression test for #730 (step 5): rotated and nested hover uses the hit-test's geometry.

Hover now comes from the same descent as clicks (step 2's localToParent / parentToLocal,
children in the space they are drawn in, clipping). Fails at 862946ef because the old hover
walk did not clip and did not put ancestors on an overflowing child's path:
- a child of a clipping (clip_children) Frame was entered where it overflows the Frame,
  outside the Frame's drawn (rotated) box, where it is not drawn (plan 4.2);
- an unclipped Frame's child drawn outside the Frame entered the child but not the Frame,
  so the ancestor was not on its path (row 9, review N1).
The rotated, pivoted cases are guards: click and hover must pick the same drawable.
"""
import sys
import mcrfpy
from mcrfpy import automation

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def fresh(name):
    s = mcrfpy.Scene(name)
    s.activate()
    automation.moveTo((799, 599))
    return s


def hooks(d, name, log):
    d.on_enter = lambda pos: log.append(("enter", name))
    d.on_exit = lambda pos: log.append(("exit", name))
    d.on_click = lambda pos, b, st: log.append(("click", name)) if st == mcrfpy.InputState.PRESSED else None


# A clipping Frame turned 180 degrees about its centre: local (x, y) is drawn at
# (300 - x, 300 - y), so the box is still (200..300, 200..300) but its children are mirrored.
s = fresh("h730_rotated_clip")
log = []
box = mcrfpy.Frame(pos=(250, 250), size=(100, 100), clip_children=True)
box.origin = (50, 50)   # #692: pos places the origin, the centre: the box is 200..300
box.rotation = 180
inner = mcrfpy.Frame(pos=(10, 10), size=(20, 20)); hooks(inner, "inner", log)
over = mcrfpy.Frame(pos=(90, 50), size=(40, 20)); hooks(over, "over", log)   # overflows local x 100..130
box.children.append(inner); box.children.append(over)
s.children.append(box)

automation.moveTo((280, 280))   # local (20, 20): inside `inner` as drawn
check(log == [("enter", "inner")], f"rotated: hover where the child is drawn enters it (got {log})")
automation.click((280, 280))
check(log[-1] == ("click", "inner"), f"rotated: the click there hits the same child (got {log})")
log.clear()
automation.moveTo((220, 220))   # local (80, 80): where `inner` would be unrotated
check(log == [("exit", "inner")], f"rotated: the unrotated place is not the child (got {log})")
log.clear()
automation.moveTo((205, 240))   # local (95, 60): `over`, inside the box
check(log == [("enter", "over")], f"rotated clip: the part inside the box is hoverable (got {log})")
log.clear()
automation.moveTo((180, 240))   # local (120, 60): `over`, outside the box: clipped, not drawn
check(log == [("exit", "over")] and not over.hovered,
      f"rotated clip: the part outside the clipping box is not hoverable (got {log})")

# An unclipped Frame: a child drawn outside it is on a path that includes the Frame.
s = fresh("h730_overflow")
log = []
panel = mcrfpy.Frame(pos=(100, 100), size=(50, 50)); hooks(panel, "panel", log)
tip = mcrfpy.Frame(pos=(80, 0), size=(40, 40)); hooks(tip, "tip", log)   # drawn at 180..220
panel.children.append(tip)
s.children.append(panel)
automation.moveTo((200, 120))
check(log == [("enter", "panel"), ("enter", "tip")],
      f"overflow: the overflowing child's ancestor is entered first (got {log})")
check(panel.hovered and tip.hovered, "overflow: both hovered")
log.clear()
automation.click((200, 120))
check(log[:1] == [("click", "tip")], f"overflow: click and hover agree (got {log})")
log.clear()
automation.moveTo((400, 400))
check(log == [("exit", "tip"), ("exit", "panel")], f"overflow: exits, deepest first (got {log})")

# Nested under an offset, rotated parent with an origin: a Circle's disc, not its box.
s = fresh("h730_nested_shape")
log = []
holder = mcrfpy.Frame(pos=(400, 400), size=(200, 200))
holder.origin = (100, 100)    # #692: pos places the origin, the centre: the box is 300..500
holder.rotation = 90
dot = mcrfpy.Circle(radius=20, center=(50, 100)); hooks(dot, "dot", log)
# #812: children turn with their parent on every path: local (50, 100) is 50 left of the origin,
# turned a quarter it is 50 above it, at (400, 350)
holder.children.append(dot)
s.children.append(holder)
automation.moveTo((400, 350))
check(log == [("enter", "dot")], f"nested circle: entered at its centre (got {log})")
log.clear()
automation.moveTo((417, 333))   # inside the disc's bounding box, outside the disc
check(log == [("exit", "dot")], f"nested circle: the box corner is not the disc (got {log})")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
