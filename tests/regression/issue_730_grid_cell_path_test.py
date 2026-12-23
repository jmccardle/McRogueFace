"""Regression test for #730 (step 4): a Grid's cell click is the innermost step of the path.

The cell is treated as the grid view's innermost child (plan 3.4, row 12): `on_cell_click`
runs first, then the view's own `on_click` only if the cell handler returned falsy (or no
cell is under the point), then the view's ancestors, until a handler returns truthy. It used
to be the view's `on_click`, then `on_cell_click`, both always, and never an ancestor.

Also covered:
- a click on a drawable in `grid.children` reaches the view's on_click, never on_cell_click;
- a point inside the view but off the map: no cell, the view's on_click;
- rotated grids and grids nested in a Frame and in another grid's children report the cell
  under the point;
- row 22: a cell handler that raised stops the view's on_click (continue mode);
- under capture (#590): a release over the grid reports its cell; a release elsewhere goes to
  the view's on_click only;
- no stale cell: a click a grid child took leaves nothing behind for a later click (#365).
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
scene = mcrfpy.Scene("issue730_cells")
scene.activate()
TEX = mcrfpy.default_texture
log = []


def reset():
    while len(scene.children):
        scene.children.pop()
    log.clear()


def view_handler(name, ret=None):
    def on_click(pos, button, state):
        log.append((name, state))
        return ret
    return on_click


def cell_handler(name="cell", ret=None):
    def on_cell_click(cell, button, state):
        log.append((name, (int(cell.x), int(cell.y)), state))
        return ret
    return on_cell_click


def presses():
    return [e for e in log if e[-1] == P]


def make_grid(pos=(100, 100)):
    # 4x4 cells of 16 px: the view is 64x64 at `pos`, cell (cx, cy) at pos + 16 * (cx, cy)
    return mcrfpy.Grid(grid_size=(4, 4), pos=pos, size=(64, 64), texture=TEX)


# --- order: cell first, then the view, then ancestors -------------------------------------------
reset()
outer = mcrfpy.Frame(pos=(0, 0), size=(400, 400))
outer.on_click = view_handler("outer")
grid = make_grid()
grid.on_click = view_handler("view")
grid.on_cell_click = cell_handler()
outer.children.append(grid)
scene.children.append(outer)
automation.click((100 + 16 + 4, 100 + 32 + 4))   # cell (1, 2)
check(presses() == [("cell", (1, 2), P), ("view", P), ("outer", P)],
      f"cell, then view, then the ancestor (got {presses()})")

log.clear()
grid.on_cell_click = cell_handler(ret=True)
automation.click((104, 104))
check(presses() == [("cell", (0, 0), P)], f"a truthy cell return consumes (got {presses()})")

log.clear()
grid.on_cell_click = cell_handler()
grid.on_click = view_handler("view", True)
automation.click((104, 104))
check(presses() == [("cell", (0, 0), P), ("view", P)],
      f"a truthy view return stops before the ancestor (got {presses()})")

# Cell handler only: it still makes the view a click target.
log.clear()
grid.on_click = None
automation.click((104, 104))
check(presses() == [("cell", (0, 0), P), ("outer", P)],
      f"with no view on_click the cell click bubbles to the ancestor (got {presses()})")

# Subclass methods: same order and rule.


class CellGrid(mcrfpy.Grid):
    def on_cell_click(self, cell, button, state):
        log.append(("m-cell", (int(cell.x), int(cell.y)), state))

    def on_click(self, pos, button, state):
        log.append(("m-view", state))
        return True


reset()
g2 = CellGrid(grid_size=(4, 4), pos=(100, 100), size=(64, 64), texture=TEX)
scene.children.append(g2)
automation.click((120, 104))
check(presses() == [("m-cell", (1, 0), P), ("m-view", P)],
      f"subclass methods: cell, then view (got {presses()})")

# --- grid children cover cells -------------------------------------------------------------------
reset()
grid = make_grid()
grid.on_click = view_handler("view")
grid.on_cell_click = cell_handler()
child = mcrfpy.Frame(pos=(0, 0), size=(16, 16))   # grid world: over cell (0, 0)
child.on_click = view_handler("child")
grid.children.append(child)
scene.children.append(grid)
automation.click((104, 104))
check(presses() == [("child", P), ("view", P)],
      f"a grid child's click bubbles to the view's on_click, not on_cell_click (got {presses()})")

# No stale cell: the child consumes, then a click outside every grid fires no cell.
log.clear()
child.on_click = view_handler("child", True)
automation.click((104, 104))
other = mcrfpy.Frame(pos=(300, 300), size=(50, 50))
other.on_click = view_handler("other")
scene.children.append(other)
automation.click((310, 310))
check(presses() == [("child", P), ("other", P)],
      f"no cell is left over from a click the child took (got {presses()})")

# --- off the map: no cell --------------------------------------------------------------------------
reset()
grid = mcrfpy.Grid(grid_size=(2, 2), pos=(100, 100), size=(64, 64), texture=TEX)
grid.on_click = view_handler("view")
grid.on_cell_click = cell_handler()
scene.children.append(grid)
automation.click((150, 150))   # local (50, 50): past the 32 px map
check(presses() == [("view", P)], f"off the map: the view's on_click only (got {presses()})")

# --- rotated grid --------------------------------------------------------------------------------
reset()
grid = make_grid(pos=(132, 132))    # #692: pos places the origin, the view's centre (100..164 unrotated)
grid.on_cell_click = cell_handler(ret=True)
grid.origin = (32, 32)
grid.rotation = 90
scene.children.append(grid)
# local L -> parent = pos + R(L - origin); R(90) maps (x, y) to (-y, x) (y down).
# Cell (0, 0) centre L = (8, 8): L - origin = (-24, -24) -> (24, -24) -> (156, 108).
# Cell (3, 0) centre L = (56, 8): (24, -24) -> (24, 24) -> (156, 156).
automation.click((156, 108))
automation.click((156, 156))
check(presses() == [("cell", (0, 0), P), ("cell", (3, 0), P)],
      f"a rotated grid reports the cell drawn under the point (got {presses()})")

# --- nested grids --------------------------------------------------------------------------------
reset()
holder = mcrfpy.Frame(pos=(50, 50), size=(300, 300))
holder.on_click = view_handler("holder")
grid = make_grid(pos=(50, 50))       # scene (100, 100)
grid.on_cell_click = cell_handler("frame-grid")
holder.children.append(grid)
scene.children.append(holder)
automation.click((100 + 48 + 2, 100 + 16 + 2))   # cell (3, 1)
check(presses() == [("frame-grid", (3, 1), P), ("holder", P)],
      f"a grid inside a frame (got {presses()})")

reset()
big = mcrfpy.Grid(grid_size=(10, 10), pos=(0, 0), size=(320, 320), texture=TEX)
big.on_cell_click = cell_handler("big")
small = make_grid(pos=(100, 100))    # grid-world pixels of `big`; scene (100, 100) at zoom 1
small.on_cell_click = cell_handler("small")
big.children.append(small)
scene.children.append(big)
automation.click((100 + 32 + 2, 100 + 2))          # small cell (2, 0)
check(presses() == [("small", (2, 0), P)],
      "a grid inside a grid's children reports its own cell; the outer grid's cells are "
      f"siblings of the child, not its ancestors (got {presses()})")
log.clear()
automation.click((10, 10))
check(presses() == [("big", (0, 0), P)], f"the outer grid's own cell (got {presses()})")

# --- row 22: a raising cell handler stops the view's on_click ------------------------------------
reset()
grid = make_grid()
grid.on_click = view_handler("view")


def boom(cell, button, state):
    log.append(("boom", state))
    if state == P:                       # the press only: the release below must not raise
        raise RuntimeError("expected: issue_730 cell path test")


grid.on_cell_click = boom
scene.children.append(grid)
mcrfpy.config.exit_on_exception = False
real_stderr, sys.stderr = sys.stderr, io.StringIO()
try:
    automation.mouseDown((104, 104))
finally:
    captured, sys.stderr = sys.stderr.getvalue(), real_stderr
    mcrfpy.config.exit_on_exception = True
check(captured.count("Traceback (most recent call last)") == 1
      and captured.count("RuntimeError: expected: issue_730 cell path test") == 1,
      "continue mode: the raise was reported once, on sys.stderr (%d tracebacks, %d lines)"
      % (captured.count("Traceback (most recent"), captured.count("\n")))
check(log == [("boom", P)], f"a cell handler that raised stops the view's on_click (got {log})")
check(mcrfpy.mouse.capture is None, "a handler that raised takes no capture")
automation.mouseUp((104, 104))

# --- under capture ---------------------------------------------------------------------------------
reset()
grid = make_grid()
grid.on_click = view_handler("view")


def taking_cell(cell, button, state):
    log.append(("cell", (int(cell.x), int(cell.y)), state))
    return state == P


grid.on_cell_click = taking_cell
scene.children.append(grid)
automation.mouseDown((104, 104))
check(mcrfpy.mouse.capture is grid, "a consumed cell press captures for the view")
automation.mouseUp((100 + 48 + 2, 104))          # over the grid, cell (3, 0)
check(log == [("cell", (0, 0), P), ("cell", (3, 0), R), ("view", R)],
      f"a captured release over the grid reports its cell, then the view (got {log})")
check(mcrfpy.mouse.capture is None, "the release ends the capture")

log.clear()
automation.mouseDown((104, 104))
automation.mouseUp((500, 500))                   # elsewhere
check(log == [("cell", (0, 0), P), ("view", R)],
      f"a captured release elsewhere goes to the view's on_click only (got {log})")

log.clear()
cover = mcrfpy.Frame(pos=(150, 100), size=(50, 50))   # over cells (3, 0..2) and beyond
cover.on_click = view_handler("cover")
scene.children.append(cover)
automation.mouseDown((104, 104))
automation.mouseUp((155, 104))
check(log == [("cell", (0, 0), P), ("view", R)],
      f"a captured release over a drawable covering the grid is 'elsewhere' (got {log})")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
