"""Regression test for #730 (step 5): grid cell enter/exit come from the hover hit path.

UIGridView::updateHover (a second, per-purpose hover walk) is gone: the view gets
MouseEnter/Move/Exit through onInput on the one hover path, as a target when it has a hover
handler, through the passive set (inputTracks) when it has none. Fails at 862946ef because:
- grid.hovered_cell inside on_cell_enter was the OLD cell (row 18);
- a grid covered by a hover-handling drawable kept its hovered cell under it (row 19);
- cell hover ignored scene.pos (row 23, as all hover did);
- grid.grid_data = other left hovered_cell naming a cell of the old map (plan 4.4/step 5).
Guards: a handler-less grid tracks hovered_cell and stays click-transparent; a rotated grid
reports the cell that is drawn under the pointer, the cell a click there gets.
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


def cell(v):
    return (int(v.x), int(v.y))


def make_grid(log):
    # 5x5 cells of 16 px filling an 80x80 view: with the default camera, local == grid world.
    g = mcrfpy.Grid(grid_size=(5, 5), pos=(100, 100), size=(80, 80), texture=mcrfpy.default_texture)
    g.on_cell_enter = lambda c: log.append(("enter", cell(c), g.hovered_cell))
    g.on_cell_exit = lambda c: log.append(("exit", cell(c), g.hovered_cell))
    return g


# 1. Row 18: hovered_cell inside the callbacks is the new cell (None in the final exit).
s = fresh("h730_cells_order")
log = []
g = make_grid(log)
s.children.append(g)
automation.moveTo((108, 108))
automation.moveTo((124, 108))
automation.moveTo((10, 10))
check(log == [("enter", (0, 0), (0, 0)), ("exit", (0, 0), (1, 0)), ("enter", (1, 0), (1, 0)),
              ("exit", (1, 0), None)],
      f"1: hovered_cell is assigned before the cell callbacks fire (got {log})")

# 2. Row 19: a hover-handling drawable over the grid takes the hover; the grid's cell exits.
s = fresh("h730_cells_covered")
log = []
g = make_grid(log)
cover = mcrfpy.Frame(pos=(100, 100), size=(16, 16))
cover.on_enter = lambda pos: log.append(("cover",))
s.children.append(g); s.children.append(cover)
automation.moveTo((124, 108))
log.clear()
automation.moveTo((108, 108))
check(log == [("exit", (1, 0), None), ("cover",)],
      f"2: moving onto a covering hover target exits the cell first (got {log})")
check(g.hovered_cell is None, f"2: a covered grid hovers no cell (got {g.hovered_cell})")

# 3. scene.pos is honoured for cells as for everything else.
s = fresh("h730_cells_scene_pos")
log = []
g = make_grid(log)
s.children.append(g)
s.pos = (200, 0)
automation.moveTo((108, 108))
check(log == [] and g.hovered_cell is None,
      f"3: where the grid would be without scene.pos: no cell (got {log})")
automation.moveTo((308, 124))
check(log == [("enter", (0, 1), (0, 1))], f"3: where the grid is drawn: its cell (got {log})")

# 4. A handler-less grid tracks hovered_cell natively and does not block clicks below it.
s = fresh("h730_cells_native")
clicks = []
under = mcrfpy.Frame(pos=(0, 0), size=(400, 400))
under.on_click = lambda pos, b, st: clicks.append(st)
plain = mcrfpy.Grid(grid_size=(5, 5), pos=(100, 100), size=(80, 80), texture=mcrfpy.default_texture)
s.children.append(under); s.children.append(plain)
automation.moveTo((140, 156))
check(plain.hovered_cell == (2, 3), f"4: hovered_cell tracked with no handler (got {plain.hovered_cell})")
automation.click((140, 156))
check(len(clicks) == 2, f"4: a handler-less grid is click-transparent (got {clicks})")
automation.moveTo((10, 10))
check(plain.hovered_cell is None, f"4: leaving clears it (got {plain.hovered_cell})")

# 5. A rotated grid: the cell drawn under the pointer, the one a click there gets.
s = fresh("h730_cells_rotated")
log = []
g = make_grid(log)
g.origin = (40, 40)
g.pos = (140, 140)  # #692: pos places the origin (the view's centre), so the view stays at 100..180
g.rotation = 180   # local (x, y) is drawn at (180 - x, 180 - y)
clicked = []
g.on_cell_click = lambda c, b, st: clicked.append(cell(c))
s.children.append(g)
automation.moveTo((110, 110))   # local (70, 70): cell (4, 4); unrotated it would be (0, 0)
check(log == [("enter", (4, 4), (4, 4))], f"5: rotated grid: the drawn cell is entered (got {log})")
automation.click((110, 110))
check(clicked == [(4, 4), (4, 4)], f"5: the click there gets the same cell (got {clicked})")

# 6. Swapping the grid's data clears the hovered cell (its cell exits).
s = fresh("h730_cells_swap")
log = []
g = make_grid(log)
s.children.append(g)
automation.moveTo((140, 140))
log.clear()
g.grid_data = mcrfpy.GridData(grid_size=(5, 5), texture=mcrfpy.default_texture)
check(g.hovered_cell is None, f"6: a new map hovers no cell until the pointer moves (got {g.hovered_cell})")
check(log == [("exit", (2, 2), None)], f"6: the old cell exits (got {log})")
automation.moveTo((141, 141))
check(g.hovered_cell == (2, 2), f"6: the next motion hovers the new map's cell (got {g.hovered_cell})")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
