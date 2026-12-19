"""Regression test for #730 (step 6): the wheel over a Grid reaches only the view's on_scroll.

There is no cell-level scroll (plan 6): grid.hovered_cell is current when the view's on_scroll
runs, because the pointer moved there first (a real wheel turn happens where the pointer is;
automation.scroll(n, pos) moves it there first). on_cell_click never receives the wheel, and a
grid with only cell handlers is transparent to it. The wheel leaves hover where it is.

Fails at 90ae971b because: the wheel reached on_cell_click (and on_click) as SCROLL_UP/DOWN;
the view had no on_scroll.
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


def v(p):
    return (round(p.x, 3), round(p.y, 3))


log = []


def make_grid():
    # 5x5 cells of 16 px filling an 80x80 view at (100, 100).
    g = mcrfpy.Grid(grid_size=(5, 5), pos=(100, 100), size=(80, 80), texture=mcrfpy.default_texture)
    g.on_cell_click = lambda c, b, s: log.append(("cell_click", (int(c.x), int(c.y)), b, s)) or True
    g.on_click = lambda p, b, s: log.append(("click", b, s)) or True
    g.on_cell_enter = lambda c: log.append(("cell_enter", (int(c.x), int(c.y))))
    g.on_cell_exit = lambda c: log.append(("cell_exit", (int(c.x), int(c.y))))
    return g


# 1. The view's on_scroll gets the wheel; hovered_cell is the cell under the pointer during it.
s = fresh("g730_scroll")
g = make_grid()
g.on_scroll = lambda p, d: log.append(("scroll", v(p), v(d), g.hovered_cell)) or True
s.children.append(g)
log.clear()
automation.scroll(1, (140, 108))
check(log == [("cell_enter", (2, 0)), ("scroll", (140, 108), (0, 1), (2, 0))],
      f"1: the pointer moves there, then on_scroll runs with hovered_cell current (got {log})")
log.clear()
automation.scroll(-2, (124, 124))
check(log == [("cell_exit", (2, 0)), ("cell_enter", (1, 1)), ("scroll", (124, 124), (0, -2), (1, 1))],
      f"1: a scroll at another cell: hover first, then on_scroll (got {log})")
log.clear()
automation.scroll(3)
check(log == [("scroll", (124, 124), (0, 3), (1, 1))],
      f"1: a scroll where the pointer is changes no hover (got {log})")
check(g.hovered_cell == (1, 1), f"1: hovered_cell is unchanged after on_scroll (got {g.hovered_cell})")
check(not any(e[0] in ("cell_click", "click") for e in log), "1: the wheel reaches neither click handler")

# 2. A grid with cell handlers and on_click but no on_scroll is transparent to the wheel.
s = fresh("g730_transparent")
under = mcrfpy.Frame(pos=(0, 0), size=(400, 400))
under.on_scroll = lambda p, d: log.append(("under", v(d))) or True
s.children.append(under)
g = make_grid()
s.children.append(g)
automation.moveTo((140, 140))
log.clear()
automation.scroll(1)
check(log == [("under", (0, 1))], f"2: no on_scroll on the grid: the wheel goes below it (got {log})")

# 3. A grid child takes the wheel first; unconsumed it bubbles to the view's on_scroll.
s = fresh("g730_child")
g = make_grid()
g.on_scroll = lambda p, d: log.append(("view", v(d))) or True
kid = mcrfpy.Frame(pos=(0, 0), size=(32, 32))
kid.on_scroll = lambda p, d: log.append(("kid", v(d)))
g.children.append(kid)
s.children.append(g)
log.clear()
automation.scroll(1, (110, 110))
check([e for e in log if e[0] in ("kid", "view")] == [("kid", (0, 1)), ("view", (0, 1))],
      f"3: a grid child's unconsumed wheel bubbles to the view (got {log})")

# 4. A grid subclass method.
class WheelGrid(mcrfpy.Grid):
    def on_scroll(self, pos, delta):
        log.append(("method", v(delta), self.hovered_cell))
        return True


s = fresh("g730_method")
wg = WheelGrid(grid_size=(5, 5), pos=(100, 100), size=(80, 80), texture=mcrfpy.default_texture)
s.children.append(wg)
log.clear()
automation.scroll(-1, (172, 172), horizontal=True)
check(log == [("method", (-1, 0), (4, 4))], f"4: Grid subclass on_scroll, hovered_cell current (got {log})")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
