"""Regression test for #730 (step 4): which drawable a click hits.

Opacity is per kind (plan 4.3): a drawable is a click target only if it handles clicks. One
hit-test finds the topmost such drawable, descending into children in the space they are
drawn in, honouring clipping and draw order.

- row 14: a hover-only drawable on top (property or subclass method) does not block a click
  to what is beneath it;
- row 9: a child drawn outside an unclipped Frame is clickable there, and its click bubbles to
  the Frame although the point is outside the Frame's box; outside a clipping Frame or a Grid
  it is not clickable;
- row 24: Frame children whose z_index changed are hit-tested in the new order before any
  draw (they used to be tested in the stale order until the next render).
"""
import sys
import mcrfpy
from mcrfpy import automation

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


scene = mcrfpy.Scene("issue730_opacity")
scene.activate()
log = []


def clicker(name, ret=None):
    def on_click(pos, button, state):
        if state == mcrfpy.InputState.PRESSED:
            log.append(name)
        return ret
    return on_click


def reset():
    while len(scene.children):
        scene.children.pop()
    log.clear()


# --- row 14: hover-only on top ------------------------------------------------------------------
reset()
below = mcrfpy.Frame(pos=(0, 0), size=(200, 200))
below.on_click = clicker("below")
highlight = mcrfpy.Frame(pos=(0, 0), size=(200, 200))
highlight.on_enter = lambda pos: None
highlight.on_move = lambda pos: None
scene.children.append(below)
scene.children.append(highlight)
automation.click((50, 50))
check(log == ["below"], f"a hover-only Frame on top does not block the click (got {log})")


class Glow(mcrfpy.Frame):
    def on_enter(self, pos):
        pass

    def on_exit(self, pos):
        pass


reset()
below = mcrfpy.Frame(pos=(0, 0), size=(200, 200))
below.on_click = clicker("below")
scene.children.append(below)
scene.children.append(Glow(pos=(0, 0), size=(200, 200)))
automation.click((50, 50))
check(log == ["below"], f"a hover-only subclass on top does not block the click (got {log})")

# A hover-only child of a clickable frame: the click goes to the frame.
reset()
parent = mcrfpy.Frame(pos=(0, 0), size=(200, 200))
parent.on_click = clicker("parent")
tip = mcrfpy.Frame(pos=(10, 10), size=(50, 50))
tip.on_enter = lambda pos: None
parent.children.append(tip)
scene.children.append(parent)
automation.click((20, 20))
check(log == ["parent"], f"a hover-only child passes the click to its parent (got {log})")

# --- row 9: children outside their parent's box --------------------------------------------------
reset()
frame = mcrfpy.Frame(pos=(100, 100), size=(50, 50))
frame.on_click = clicker("frame")
overflow = mcrfpy.Frame(pos=(60, 0), size=(40, 40))   # scene x 160-200: outside the frame
overflow.on_click = clicker("overflow")
frame.children.append(overflow)
scene.children.append(frame)
automation.click((170, 110))
check(log == ["overflow", "frame"],
      f"a child outside an unclipped frame is clickable and bubbles to it (got {log})")

reset()
frame = mcrfpy.Frame(pos=(100, 100), size=(50, 50))
frame.on_click = clicker("frame")
frame.clip_children = True
overflow = mcrfpy.Frame(pos=(60, 0), size=(40, 40))
overflow.on_click = clicker("overflow")
frame.children.append(overflow)
scene.children.append(frame)
automation.click((170, 110))
check(log == [], f"a child outside a clipping frame is not clickable (got {log})")

reset()
grid = mcrfpy.Grid(grid_size=(4, 4), pos=(100, 100), size=(64, 64),
                   texture=mcrfpy.default_texture)
grid.on_click = clicker("grid")
outside = mcrfpy.Frame(pos=(80, 0), size=(40, 40))   # grid world x 80-120: past the 64 px view
outside.on_click = clicker("grid-child")
grid.children.append(outside)
scene.children.append(grid)
automation.click((190, 110))
check(log == [], f"a grid child outside the grid's box is not clickable (got {log})")

# --- row 24: z_index changes are honoured before a draw ------------------------------------------
reset()
frame = mcrfpy.Frame(pos=(0, 0), size=(200, 200))
a = mcrfpy.Frame(pos=(0, 0), size=(100, 100))
b = mcrfpy.Frame(pos=(0, 0), size=(100, 100))
a.on_click = clicker("a", True)
b.on_click = clicker("b", True)
frame.children.append(a)
frame.children.append(b)           # b is on top (later, same z_index)
scene.children.append(frame)
automation.click((10, 10))
check(log == ["b"], f"the later child is on top (got {log})")
log.clear()
a.z_index = b.z_index + 1         # no draw happens before the next click
automation.click((10, 10))
check(log == ["a"], f"raising a's z_index puts it on top for the next click (got {log})")

# Same at the scene root.
reset()
a = mcrfpy.Frame(pos=(0, 0), size=(100, 100))
b = mcrfpy.Frame(pos=(0, 0), size=(100, 100))
a.on_click = clicker("a", True)
b.on_click = clicker("b", True)
scene.children.append(a)
scene.children.append(b)
automation.click((10, 10))
log.clear()
a.z_index = b.z_index + 1
automation.click((10, 10))
check(log == ["a"], f"root z_index change is honoured too (got {log})")

# Invisible drawables are not hit, and neither are their children.
reset()
below = mcrfpy.Frame(pos=(0, 0), size=(200, 200))
below.on_click = clicker("below")
hidden = mcrfpy.Frame(pos=(0, 0), size=(200, 200))
hidden.on_click = clicker("hidden", True)
kid = mcrfpy.Frame(pos=(0, 0), size=(50, 50))
kid.on_click = clicker("kid", True)
hidden.children.append(kid)
hidden.visible = False
scene.children.append(below)
scene.children.append(hidden)
automation.click((10, 10))
check(log == ["below"], f"an invisible frame and its children are not hit (got {log})")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
