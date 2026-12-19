"""Regression test for #730 (step 6): TerminalLayer.scroll(pos, delta, mods=None) and
TerminalLayer.scroll_history(rows).

With MouseButton.SCROLL_* gone, term.mouse() no longer takes the wheel. term.scroll(pos, delta)
reports it: one wheel press (buttons 4-7: up, down, left, right) per whole notch of delta, the
fractions accumulated across calls, per axis; pos is a cell, as for mouse(). Its arguments are
on_scroll's, so a Grid's on_scroll can forward to it. Scrolling the history, which scroll(rows)
used to do, is scroll_history(rows), unchanged; scroll(3) is a TypeError, not an alias.

Fails at 90ae971b because: scroll() took an int (rows) and nothing took a wheel delta;
scroll_history did not exist.
"""
import sys
import mcrfpy
from mcrfpy import automation

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


class Term:
    def __init__(self, modes=b"\x1b[?1000h\x1b[?1006h", text=b""):
        self.out = []
        self.t = mcrfpy.TerminalLayer(grid_size=(20, 6), scrollback=100, on_output=self.out.append)
        if text:
            self.t.write(text)
        self.t.write(modes)
        self.out.clear()

    def s(self, *a, **k):
        k.setdefault("mods", "")
        r = self.t.scroll(*a, **k)
        check(r is None, "scroll() returns None")
        b = b"".join(self.out)
        self.out.clear()
        return b


UP, DOWN, LEFT, RIGHT = (b"\x1b[<%d;3;4M" % n for n in (64, 65, 66, 67))

# --- one wheel press per notch, by direction -----------------------------------------------------------
t = Term()
check(t.s((2, 3), (0, 1)) == UP, "delta (0, 1): wheel up (button 4)")
check(t.s((2, 3), (0, -1)) == DOWN, "delta (0, -1): wheel down (button 5)")
check(t.s((2, 3), (-1, 0)) == LEFT, "delta (-1, 0): wheel left (button 6)")
check(t.s((2, 3), (1, 0)) == RIGHT, "delta (1, 0): wheel right (button 7)")
check(t.s((2, 3), mcrfpy.Vector(0, 3)) == UP * 3, "delta (0, 3), a Vector: three presses")
check(t.s((2, 3), (0, -2)) == DOWN * 2, "delta (0, -2): two presses")
check(t.s(mcrfpy.Vector(2, 3), (0, 1), mods="shift") == b"\x1b[<68;3;4M", "mods are reported (shift)")
check(t.s(pos=(2, 3), delta=(0, 1)) == UP, "keywords pos= and delta=")

# --- fractions accumulate, per axis -------------------------------------------------------------------------
t = Term()
check(t.s((2, 3), (0, 0.5)) == b"", "half a notch sends nothing yet")
check(t.s((2, 3), (0, 0.5)) == UP, "the second half completes one notch")
check(t.s((2, 3), (0, 1.25)) == UP, "1.25: one press, a quarter kept")
check(t.s((2, 3), (0, 0.75)) == UP, "...which 0.75 completes")
check(t.s((2, 3), (0.5, 0)) == b"", "the x axis keeps its own remainder")
check(t.s((2, 3), (0, -0.5)) == b"", "a half notch down")
check(t.s((2, 3), (0, 0.5)) == b"", "cancelled by a half notch up: nothing sent")
check(t.s((2, 3), (0.5, 0)) == RIGHT, "the x remainder completes a notch right")

# --- reporting off: nothing is sent -------------------------------------------------------------------------------
t = Term(modes=b"")
check(t.s((2, 3), (0, 1)) == b"", "mouse reporting off: nothing is sent")

# --- bad arguments ------------------------------------------------------------------------------------------------------
t = Term()
for args, exc, what in (((3,), TypeError, "scroll(3), the old rows form"),
                        (((2, 3),), TypeError, "no delta"),
                        (((2, 3), 1), TypeError, "a scalar delta"),
                        (((2, 3), (0, float("nan"))), ValueError, "a NaN delta"),
                        (((2, 3), (float("inf"), 0)), ValueError, "an infinite delta"),
                        (((float("nan"), 0), (0, 1)), ValueError, "a NaN pos")):
    try:
        t.t.scroll(*args)
        check(False, f"{what} raises {exc.__name__}")
    except exc:
        check(True, f"{what} raises {exc.__name__}")
    t.out.clear()

# --- scroll_history(rows): the old scroll(rows) ------------------------------------------------------------------------
t = Term(modes=b"", text=b"\r\n".join(b"line %d" % i for i in range(40)))
check(t.t.scroll_offset == 0, "live screen to start")
t.t.scroll_history(3)
check(t.t.scroll_offset == 3, f"scroll_history(3) goes 3 rows back (got {t.t.scroll_offset})")
t.t.scroll_history(-1)
check(t.t.scroll_offset == 2, f"scroll_history(-1) comes 1 row forward (got {t.t.scroll_offset})")
t.t.scroll_history(-100)
check(t.t.scroll_offset == 0, "clamped at the live screen")
t.t.scroll_history(1000)
check(t.t.scroll_offset == t.t.scrollback_rows, "clamped at the oldest row")
try:
    t.t.scroll_history((0, 1))
    check(False, "scroll_history takes an int")
except TypeError:
    check(True, "scroll_history takes an int")
check(t.out == [], "scroll_history sends nothing to the program")

# --- forwarded from a Grid's on_scroll -----------------------------------------------------------------------------------
scene = mcrfpy.Scene("t730_scroll")
scene.activate()
t = Term()
grid = mcrfpy.Grid(grid_size=(20, 6), texture=t.t.texture, pos=(0, 0), layers=[t.t])
scene.children.append(grid)
cw, ch = t.t.texture.sprite_width, t.t.texture.sprite_height


def on_scroll(pos, delta):
    t.t.scroll((pos.x / cw, pos.y / ch), delta, mods="")
    return True


grid.on_scroll = on_scroll
automation.scroll(1, (2 * cw + 1, 3 * ch + 1))
check(b"".join(t.out) == UP, f"grid.on_scroll -> term.scroll: wheel up at cell (2, 3) (got {b''.join(t.out)!r})")
t.out.clear()
automation.scroll(1, (2 * cw + 1, 3 * ch + 1), horizontal=True)
check(b"".join(t.out) == RIGHT, f"automation.scroll(+1, horizontal=True) is wheel right (got {b''.join(t.out)!r})")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
