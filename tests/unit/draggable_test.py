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

# ---- every drawable type that has `draggable` is really dragged (#730 review) -------------------
# Each type is listed with how to make one at (100, 100) and a point on it, relative to its
# position, where a left press is one the type does not act on (a widget's own action keeps the
# press: a TreeView row, a ScrollView scrollbar, a Panel title-bar button). A type with
# `draggable` that is missing here fails the test, so a new drawable cannot be forgotten.
tex = mcrfpy.default_texture
MAKERS = {
    "Frame": (lambda: mcrfpy.Frame(pos=(100, 100), size=(80, 60)), (10, 10)),
    "Caption": (lambda: mcrfpy.Caption(text="drag me", pos=(100, 100)), (4, 6)),
    "Sprite": (lambda: mcrfpy.Sprite(pos=(100, 100), texture=tex, sprite_index=0, scale=4.0), (10, 10)),
    "Circle": (lambda: mcrfpy.Circle(center=(100, 100), radius=30), (0, 0)),
    "Line": (lambda: mcrfpy.Line(start=(100, 100), end=(200, 100), thickness=10), (20, 0)),
    "Arc": (lambda: mcrfpy.Arc(center=(100, 100), radius=30, start_angle=0, end_angle=360, thickness=10), (30, 0)),
    "Grid": (lambda: mcrfpy.Grid(grid_size=(4, 4), pos=(100, 100), size=(64, 64), texture=tex), (10, 10)),
    "Viewport3D": (lambda: mcrfpy.Viewport3D(pos=(100, 100), size=(80, 60)), (10, 10)),
    # Never a hit target by design (containsLocal is false: no pointer input at all, on_click
    # included), so nothing can grab it: checked below to stay that way, not dragged.
    "ParticleEmitter": None,
    "Button": (lambda: mcrfpy.Button(pos=(100, 100), size=(60, 40), icon="x"), (10, 10)),
    "ScrollView": (lambda: mcrfpy.ScrollView(pos=(100, 100), size=(80, 60)), (10, 10)),
    "TreeView": (lambda: mcrfpy.TreeView(pos=(100, 100), size=(80, 60), root=mcrfpy.TreeNode("r")), (10, 10)),
    "Panel": (lambda: mcrfpy.Panel(pos=(100, 100), size=(80, 80), title="t"), (10, 60)),
    "TextArea": (lambda: mcrfpy.TextArea(pos=(100, 100), size=(80, 60)), (10, 10)),
    "TextInput": (lambda: mcrfpy.TextInput(pos=(100, 100), size=(80, 30)), (10, 10)),
}
ALIASES = {"GridView": "Grid", "Drawable": None}   # same type / the abstract base
types = sorted(n for n in dir(mcrfpy)
               if isinstance(getattr(mcrfpy, n), type) and hasattr(getattr(mcrfpy, n), "draggable"))
for name in types:
    key = ALIASES.get(name, name)
    if key is None:
        continue
    if key not in MAKERS:
        check(False, f"mcrfpy.{name} has `draggable` but no entry in MAKERS: add one")
        continue
    if MAKERS[key] is None:
        reset()
        e = mcrfpy.ParticleEmitter(pos=(100, 100))
        e.draggable = True
        scene.children.append(e)
        automation.mouseDown((100, 100))
        automation.moveTo((140, 130))
        automation.mouseUp((140, 130))
        check(xy(e) == (100, 100), f"{name} is never hit, so it is not dragged")
        continue
    make, (gx, gy) = MAKERS[key]
    reset()
    d = make()
    scene.children.append(d)
    d.draggable = True
    x0, y0 = xy(d)
    at = (x0 + gx, y0 + gy)
    automation.moveTo(at)
    automation.mouseDown(at)
    automation.moveTo((at[0] + 40, at[1] + 30))
    automation.mouseUp((at[0] + 40, at[1] + 30))
    near(xy(d), (x0 + 40, y0 + 30), f"{name}: draggable = True drags it")

# Widget actions keep their press: a TreeView row selects, a draggable Button is moved instead
# of pressed (it acts on every press, so the drag takes the left button, as on a TextArea).
reset()
sel = []
tv = mcrfpy.TreeView(pos=(100, 100), size=(120, 80), root=mcrfpy.TreeNode("r", children=[mcrfpy.TreeNode("row")]),
                     on_select=sel.append)
tv.draggable = True
scene.children.append(tv)
row_y = 100 + mcrfpy.theme.padding + tv.cell_size.y / 2
automation.mouseDown((120, row_y))
automation.moveTo((160, row_y + 30))
automation.mouseUp((160, row_y + 30))
check(xy(tv) == (100, 100) and len(sel) == 1, f"a draggable TreeView's row press selects, no drag: {xy(tv)} {sel}")
reset()
pressed = []
b = mcrfpy.Button(pos=(100, 100), size=(60, 40), icon="x", on_press=lambda: pressed.append(1))
b.draggable = True
scene.children.append(b)
automation.click((110, 110))
check(pressed == [], "a draggable Button is not pressed by a click")
b.on_click = lambda pos, btn, act: True   # on_click consuming the press vetoes the drag
automation.mouseDown((110, 110))
automation.moveTo((150, 150))
automation.mouseUp((150, 150))
check(xy(b) == (100, 100), "on_click consuming the press vetoes a draggable Button's drag")

if failures:
    print(f"FAIL: {len(failures)} check(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
