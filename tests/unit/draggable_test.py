"""#730 (plan-730 §6.1): `draggable` on every drawable.

A draggable drawable is click-opaque. A left press that reaches it unconsumed (its on_click
passed, or it has none) is consumed, so it captures the mouse (#590); captured motion moves it
by the pointer delta in its parent's space, wherever the pointer goes; the release ends it.
Python observes with on_click (PRESSED = pick up, RELEASED = drop) and on_move. No bounds.
"""
import sys

import mcrfpy
from mcrfpy import automation

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        failures.append(msg)


P = mcrfpy.InputState.PRESSED
R = mcrfpy.InputState.RELEASED
L = mcrfpy.MouseButton.LEFT
scene = mcrfpy.Scene("draggable730")
scene.activate()


def reset():
    while len(scene.children):
        scene.children.pop()
    automation.moveTo((700, 500))


def near(a, b, msg):
    check(abs(a[0] - b[0]) < 1e-3 and abs(a[1] - b[1]) < 1e-3, f"{msg}: got {a}, want {b}")


def xy(d):
    return (d.x, d.y)


# ---- the property, on every drawable type ---------------------------------------------------
for cls, kw in ((mcrfpy.Frame, {}), (mcrfpy.Caption, {"text": "x"}), (mcrfpy.Sprite, {}),
                (mcrfpy.Circle, {"radius": 5}), (mcrfpy.Line, {"start": (0, 0), "end": (5, 5)}),
                (mcrfpy.Arc, {"radius": 5}), (mcrfpy.Grid, {"grid_size": (2, 2)})):
    d = cls(**kw)
    check(d.draggable is False, f"{cls.__name__}.draggable defaults to False")
    d.draggable = True
    check(d.draggable is True, f"{cls.__name__}.draggable can be set")
    try:
        d.draggable = 1
        check(False, f"{cls.__name__}.draggable = 1 should raise TypeError")
    except TypeError:
        check(True, f"{cls.__name__}.draggable takes a bool only")
check(isinstance(mcrfpy.Frame.draggable.__doc__, str) and "(bool" in mcrfpy.Frame.draggable.__doc__,
      "draggable is documented with its type")

# ---- a basic drag ----------------------------------------------------------------------------
reset()
f = mcrfpy.Frame(pos=(50, 50), size=(100, 100))
f.draggable = True
scene.children.append(f)
automation.mouseDown((60, 70))
check(mcrfpy.mouse.capture is f, "a left press on a draggable captures the mouse")
automation.moveTo((90, 120))
near(xy(f), (80, 100), "captured motion moves it by the pointer delta")
automation.moveTo((400, 300))      # far outside the frame: the capture still moves it
near(xy(f), (390, 280), "motion outside it still drags it (capture)")
automation.mouseUp((400, 300))
check(mcrfpy.mouse.capture is None, "the release ends the drag and the capture")
automation.moveTo((500, 400))
near(xy(f), (390, 280), "motion after the release moves nothing")

# Plain hover without a press never moves it.
automation.moveTo((420, 320))
automation.moveTo((430, 330))
near(xy(f), (390, 280), "hovering a draggable moves nothing")

# ---- a negative delta, no bounds --------------------------------------------------------------
automation.mouseDown((400, 300))
automation.moveTo((10, 5))
near(xy(f), (0, -15), "no bounds: it can go off the top of the scene")
automation.mouseUp((10, 5))

# ---- other buttons do not drag ---------------------------------------------------------------
reset()
f = mcrfpy.Frame(pos=(50, 50), size=(100, 100))
f.draggable = True
scene.children.append(f)
automation.mouseDown((60, 60), button="right")
check(mcrfpy.mouse.capture is None, "a right press does not start a drag")
automation.moveTo((100, 100))
near(xy(f), (50, 50), "right-button motion moves nothing")
automation.mouseUp((100, 100), button="right")

# ---- not draggable: nothing happens; click-opaque only while draggable -----------------------
reset()
under = mcrfpy.Frame(pos=(0, 0), size=(300, 300))
got = []
under.on_click = lambda pos, b, s: got.append(s)
top = mcrfpy.Frame(pos=(50, 50), size=(100, 100))
scene.children.append(under)
scene.children.append(top)
automation.click((60, 60))
check(got == [P, R], f"a plain frame with no handler is click-transparent (got {got})")
got.clear()
top.draggable = True
automation.mouseDown((60, 60))
check(got == [] and mcrfpy.mouse.capture is top, f"a draggable is click-opaque (got {got})")
automation.mouseUp((60, 60))
check(got == [], "and its release does not reach what is under it")

# ---- on_click observes, and can veto by consuming ---------------------------------------------
reset()
f = mcrfpy.Frame(pos=(50, 50), size=(100, 100))
f.draggable = True
seen = []


def observe(pos, button, state):
    seen.append((state, (round(pos.x), round(pos.y))))
    return None                    # pass: the drag still happens


f.on_click = observe
scene.children.append(f)
automation.mouseDown((60, 60))
automation.moveTo((70, 80))
automation.mouseUp((70, 80))
check(seen == [(P, (60, 60)), (R, (70, 80))], f"on_click sees PRESSED (pick up) and RELEASED (drop): {seen}")
near(xy(f), (60, 70), "an on_click that passes lets the drag happen")

reset()
f = mcrfpy.Frame(pos=(50, 50), size=(100, 100))
f.draggable = True
f.on_click = lambda pos, b, s: True     # consumes: the handler owns the press
scene.children.append(f)
automation.mouseDown((60, 60))
check(mcrfpy.mouse.capture is f, "an on_click that consumes still captures (its own capture)")
automation.moveTo((90, 90))
near(xy(f), (50, 50), "an on_click that consumes the press vetoes the drag")
automation.mouseUp((90, 90))

# ---- on_move observes the drag -----------------------------------------------------------------
reset()
f = mcrfpy.Frame(pos=(50, 50), size=(100, 100))
f.draggable = True
moves = []
f.on_move = lambda pos: moves.append((round(pos.x), round(pos.y), round(f.x), round(f.y)))
scene.children.append(f)
automation.mouseDown((60, 60))
automation.moveTo((80, 65))
automation.mouseUp((80, 65))
check(moves and moves[-1] == (80, 65, 70, 55), f"on_move runs after the move (a game can clamp there), with the pointer: {moves}")

# ---- a child of a draggable drags the parent? No: the press goes to the child --------------------
reset()
parent = mcrfpy.Frame(pos=(100, 100), size=(200, 200))
parent.draggable = True
child = mcrfpy.Frame(pos=(10, 10), size=(50, 50))
child.on_click = lambda pos, b, s: True
parent.children.append(child)
scene.children.append(parent)
automation.mouseDown((120, 120))       # on the child, which consumes
automation.moveTo((150, 150))
automation.mouseUp((150, 150))
near(xy(parent), (100, 100), "a child that consumes the press keeps the parent still")
automation.mouseDown((250, 250))       # on the parent alone
automation.moveTo((260, 270))
automation.mouseUp((260, 270))
near(xy(parent), (110, 120), "a press on the parent itself drags it")

# A child with a passing on_click: the press bubbles to the draggable parent, which drags.
reset()
parent = mcrfpy.Frame(pos=(100, 100), size=(200, 200))
parent.draggable = True
child = mcrfpy.Frame(pos=(10, 10), size=(50, 50))
child.on_click = lambda pos, b, s: None
parent.children.append(child)
scene.children.append(parent)
automation.mouseDown((120, 120))
check(mcrfpy.mouse.capture is parent, "a press the child passes bubbles to the draggable parent")
automation.moveTo((125, 140))
automation.mouseUp((125, 140))
near(xy(parent), (105, 120), "and the parent drags (the title-bar case)")
near(xy(child), (10, 10), "the child stays put in its parent")

# ---- a draggable child of a moved parent moves in its parent's space ----------------------------
reset()
holder = mcrfpy.Frame(pos=(200, 100), size=(300, 300))
item = mcrfpy.Frame(pos=(20, 20), size=(40, 40))
item.draggable = True
holder.children.append(item)
scene.children.append(holder)
automation.mouseDown((230, 130))
automation.moveTo((250, 125))
automation.mouseUp((250, 125))
near(xy(item), (40, 15), "a nested draggable moves by the delta, in its parent's coordinates")
near(xy(holder), (200, 100), "its parent does not move")

# ---- rotation: the grabbed point stays under the pointer -----------------------------------------
reset()
rot = mcrfpy.Frame(pos=(200, 200), size=(100, 50))
rot.rotation = 90
rot.draggable = True
scene.children.append(rot)
# rotated 90 deg about pos: local (10, 10) is at parent (190, 210)
automation.mouseDown((190, 210))
check(mcrfpy.mouse.capture is rot, "a press on a rotated draggable captures")
automation.moveTo((200, 230))
automation.mouseUp((200, 230))
near(xy(rot), (210, 220), "a rotated draggable moves by the pointer delta")

# ---- switching draggable off mid-drag ends the drag ----------------------------------------------
reset()
f = mcrfpy.Frame(pos=(50, 50), size=(100, 100))
f.draggable = True
scene.children.append(f)
automation.mouseDown((60, 60))
automation.moveTo((70, 60))
near(xy(f), (60, 50), "dragging")
f.draggable = False
automation.moveTo((120, 60))
near(xy(f), (60, 50), "draggable = False mid-drag stops it moving")
automation.mouseUp((120, 60))

# ---- a hidden scene part / removed drawable mid-drag does not jump --------------------------------
reset()
f = mcrfpy.Frame(pos=(50, 50), size=(100, 100))
f.draggable = True
scene.children.append(f)
automation.mouseDown((60, 60))
scene.children.remove(f)
automation.moveTo((300, 300))
near(xy(f), (50, 50), "a drawable removed mid-drag is not moved by the pointer")
automation.mouseUp((300, 300))

if failures:
    print(f"FAIL: {len(failures)} check(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
