"""Regression test for #730 (step 3): a drawable is a click target only if it HANDLES clicks.

A Python subclass of a drawable type used to swallow every click on it whether or not it
defined `on_click` (plan section 8, row 1): the click stopped there, and nothing under it or
around it got it. Now interest is computed from what the object really has: an `on_click`
property callable, or an `on_click` reached through the class MRO or the instance `__dict__`.

Also covered:
- row 25: `obj.on_click = f` on an instance whose class defines `on_click` lands in the
  instance `__dict__`, and `f` runs (not the class method); deleting it restores the method;
  assigning None makes the object transparent;
- a BASE class gaining (and losing) a handler after instances of a subclass exist, including
  a subclass that had its own handler-name assignment earlier (review S5), and a plain mixin
  class gaining one;
- Grid: a handler-less Grid subclass is transparent; one whose base gains `on_cell_click`
  later gets the cell click;
- hover goes through the same cache: a subclass `on_enter`, and an instance override of it.
"""
import sys
import mcrfpy
from mcrfpy import automation

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)
        print("FAIL:", msg)


def vec(v):
    return (float(v[0]), float(v[1]))


scene = mcrfpy.Scene("issue730_passthrough")
scene.activate()
TEX = mcrfpy.default_texture


def reset():
    while len(scene.children):
        scene.children.pop()
    hits = []
    below = mcrfpy.Frame(pos=(0, 0), size=(400, 400))
    below.on_click = lambda pos, button, action: hits.append("below")
    scene.children.append(below)
    return hits


def click(point):
    automation.click((int(round(point[0])), int(round(point[1]))))


# (factory(cls), a point on the drawable) per type; None = the middle of its bounds
TYPES = {
    "Frame": (mcrfpy.Frame, lambda c: c(pos=(100, 100), size=(50, 50)), (110, 110)),
    "Caption": (mcrfpy.Caption, lambda c: c(text="HELLO WORLD", pos=(100, 100)), None),
    "Sprite": (mcrfpy.Sprite, lambda c: c(pos=(100, 100), texture=TEX, sprite_index=0, scale=3),
               (110, 110)),
    "Circle": (mcrfpy.Circle, lambda c: c(center=(125, 125), radius=20), (125, 125)),
    "Line": (mcrfpy.Line, lambda c: c(start=(100, 125), end=(150, 125), thickness=10), (125, 125)),
    "Arc": (mcrfpy.Arc, lambda c: c(center=(125, 125), radius=20, thickness=10,
                                    start_angle=0, end_angle=360), (145, 125)),
    "Grid": (mcrfpy.Grid, lambda c: c(grid_size=(4, 4), pos=(100, 100), size=(64, 64),
                                      texture=TEX), (110, 110)),
    "Viewport3D": (mcrfpy.Viewport3D, lambda c: c(pos=(100, 100), size=(50, 50)), (110, 110)),
}


def point_of(d, point):
    if point is not None:
        return point
    (bx, by), (bw, bh) = vec(d.bounds[0]), vec(d.bounds[1])
    return (bx + bw / 2, by + bh / 2)


def case_row1_handlerless_subclass_is_transparent():
    for name, (base, make, point) in TYPES.items():
        Plain = type(f"Plain{name}", (base,), {})
        hits = reset()
        d = make(Plain)
        scene.children.append(d)
        click(point_of(d, point))
        check(hits == ["below", "below"],
              f"row 1 {name}: a subclass with no on_click must not swallow the click; "
              f"the drawable under it got {hits}")

        # Inside a clickable Frame: the click reaches the parent's handler.
        hits = reset()
        parent_hits = []
        parent = mcrfpy.Frame(pos=(0, 0), size=(300, 300))
        parent.on_click = lambda pos, button, action: parent_hits.append(action)
        scene.children.append(parent)
        d = make(Plain)
        parent.children.append(d)
        click(point_of(d, point))
        check(len(parent_hits) == 2 and hits == [],
              f"row 1 {name}: a handler-less subclass child must let its parent take the click; "
              f"parent got {parent_hits}, below got {hits}")

        # With a handler, it is the target and blocks what is under it.
        got = []

        def on_click(self, pos, button, action, got=got):
            got.append(action)

        Handled = type(f"Handled{name}", (base,), {"on_click": on_click})
        hits = reset()
        d = make(Handled)
        scene.children.append(d)
        click(point_of(d, point))
        check(len(got) == 2 and hits == [],
              f"{name}: a subclass on_click must take the click; got {got}, below got {hits}")


def case_hover_only_subclass_passes_clicks():
    class HoverOnly(mcrfpy.Frame):
        def on_enter(self, pos):
            pass

    hits = reset()
    scene.children.append(HoverOnly(pos=(100, 100), size=(50, 50)))
    click((110, 110))
    check(hits == ["below", "below"],
          f"a subclass with only on_enter must not take clicks; below got {hits}")


def case_row25_instance_dict():
    class_hits = []

    class WithMethod(mcrfpy.Frame):
        def on_click(self, pos, button, action):
            class_hits.append(action)

    hits = reset()
    d = WithMethod(pos=(100, 100), size=(50, 50))
    scene.children.append(d)
    click((110, 110))   # populates whatever cache there is
    check(len(class_hits) == 2 and hits == [], f"class method: got {class_hits}, below {hits}")

    inst_hits = []
    d.on_click = lambda pos, button, action: inst_hits.append(action)
    check("on_click" in vars(d), "row 25: the assignment should land in the instance __dict__")
    del class_hits[:]
    click((110, 110))
    check(len(inst_hits) == 2 and class_hits == [] and hits == [],
          f"row 25: the instance's on_click must run instead of the class method; "
          f"instance {inst_hits}, class {class_hits}, below {hits}")

    del d.on_click
    del inst_hits[:]
    click((110, 110))
    check(len(class_hits) == 2 and inst_hits == [] and hits == [],
          f"deleting the instance on_click must restore the class method; "
          f"class {class_hits}, instance {inst_hits}, below {hits}")

    d.on_click = None   # shadows the class method with no handler
    del class_hits[:]
    click((110, 110))
    check(class_hits == [] and hits == ["below", "below"],
          f"an instance on_click of None over a class method must leave it transparent; "
          f"class {class_hits}, below {hits}")


def case_base_class_gains_handler():
    class Base(mcrfpy.Frame):
        pass

    class Child(Base):
        pass

    # The child class has a handler-name assignment of its own first.
    Child.on_enter = lambda self, pos: None

    hits = reset()
    d = Child(pos=(100, 100), size=(50, 50))
    scene.children.append(d)
    click((110, 110))
    check(hits == ["below", "below"], f"before the base has on_click: below got {hits}")

    got = []
    Base.on_click = lambda self, pos, button, action: got.append(action)
    del hits[:]
    click((110, 110))
    check(len(got) == 2 and hits == [],
          f"a BASE class gaining on_click after instances exist must reach them; "
          f"got {got}, below {hits}")

    del Base.on_click
    del got[:]
    del hits[:]
    click((110, 110))
    check(got == [] and hits == ["below", "below"],
          f"the base class losing on_click must make the instance transparent again; "
          f"got {got}, below {hits}")


def case_plain_mixin_gains_handler():
    # A mixin is a plain class (no engine metaclass): its change is seen all the same.
    class Mixin:
        pass

    class Mixed(Mixin, mcrfpy.Frame):
        pass

    hits = reset()
    d = Mixed(pos=(100, 100), size=(50, 50))
    scene.children.append(d)
    click((110, 110))
    check(hits == ["below", "below"], f"mixin without on_click: below got {hits}")
    got = []
    Mixin.on_click = lambda self, pos, button, action: got.append(action)
    del hits[:]
    click((110, 110))
    check(len(got) == 2 and hits == [],
          f"a mixin gaining on_click later must reach the instance; got {got}, below {hits}")


def case_grid_cells():
    class PlainGrid(mcrfpy.Grid):
        pass

    hits = reset()
    g = PlainGrid(grid_size=(4, 4), pos=(100, 100), size=(64, 64), texture=TEX)
    scene.children.append(g)
    click((120, 120))
    check(hits == ["below", "below"], f"handler-less Grid subclass: below got {hits}")

    cells = []
    PlainGrid.on_cell_click = lambda self, cell, button, action: cells.append(
        (int(cell.x), int(cell.y), action))
    del hits[:]
    click((120, 120))   # 16 px cells: cell (1, 1)
    check(len(cells) == 2 and cells[0][:2] == (1, 1) and hits == [],
          f"a Grid class gaining on_cell_click after the instance exists must get the cell click; "
          f"cells {cells}, below {hits}")

    class CellGrid(mcrfpy.Grid):
        def on_cell_click(self, cell, button, action):
            cells.append((int(cell.x), int(cell.y), action))

    hits = reset()
    del cells[:]
    g = CellGrid(grid_size=(4, 4), pos=(100, 100), size=(64, 64), texture=TEX)
    scene.children.append(g)
    click((140, 104))   # cell (2, 0)
    check(len(cells) == 2 and cells[0][:2] == (2, 0) and hits == [],
          f"Grid subclass on_cell_click: cells {cells}, below {hits}")


def case_hover_cache():
    events = []

    class Hover(mcrfpy.Frame):
        def on_enter(self, pos):
            events.append("class-enter")

    reset()
    d = Hover(pos=(100, 100), size=(50, 50))
    scene.children.append(d)
    automation.moveTo((300, 300))
    automation.moveTo((110, 110))
    check(events == ["class-enter"], f"subclass on_enter: {events}")
    automation.moveTo((300, 300))
    d.on_enter = lambda pos: events.append("instance-enter")
    automation.moveTo((110, 110))
    check(events == ["class-enter", "instance-enter"],
          f"instance on_enter over the class method: {events}")
    automation.moveTo((300, 300))


case_row1_handlerless_subclass_is_transparent()
case_hover_only_subclass_passes_clicks()
case_row25_instance_dict()
case_base_class_gains_handler()
case_plain_mixin_gains_handler()
case_grid_cells()
case_hover_cache()

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
