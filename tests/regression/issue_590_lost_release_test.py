"""#590 TerminalLayer: a selection drag whose left release never reaches mouse() (released outside
the Grid) completes at the next event that proves the release happened:
  - motion delivered after the engine saw a left release (the pointer came back): the drag
    completes at the last position the layer saw, as a release there would have;
  - a new left press: the old drag completes the same way, then the press starts afresh.
Plain motion alone (button None) is NOT such proof: it is how every drag's motion arrives
through grid.on_move, so a drag driven only through mouse() must go on as before."""
import os
import sys

import mcrfpy
from mcrfpy import automation

errors = []


def test(name, cond, msg=""):
    if cond:
        print(f"  PASS: {name}")
    else:
        errors.append(name)
        print(f"  FAIL: {name} {msg}")


FONTS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "fonts")
FONT = mcrfpy.Font(os.path.join(FONTS, "DejaVuSansMono-Bold.ttf"))
TEX = mcrfpy.Texture.from_font(FONT, 16, codepoints=[(0x20, 0x7E)])
CW, CH = TEX.sprite_width, TEX.sprite_height
B = mcrfpy.MouseButton
S = mcrfpy.InputState
TEXT = b"hello world\r\nsecond line"
REPORT = b"\x1b[?1000h\x1b[?1006h"
GX, GY = 32, 32

scene = mcrfpy.Scene("t590")
mcrfpy.current_scene = scene


class Wired:
    """A layer in a Grid, wired the natural way (snippet 513): grid.on_click / grid.on_move."""

    def __init__(self, text=TEXT):
        self.out, self.sel = [], []
        self.t = mcrfpy.TerminalLayer(texture=TEX, grid_size=(20, 4), on_output=self.out.append)
        self.t.on_select = self.sel.append
        self.t.write(text)
        self.out.clear()
        while len(scene.children):
            scene.children.pop()
        self.g = mcrfpy.Grid(grid_size=(20, 4), texture=TEX, pos=(GX, GY), layers=[self.t])
        scene.children.append(self.g)
        self.g.on_click = lambda pos, button, state: self.t.mouse(self.cell(pos), button, state, mods=self.mods)
        self.g.on_move = lambda pos: self.t.mouse(self.cell(pos), mods=self.mods)
        self.mods = ""

    def cell(self, pos):
        return ((pos.x - GX) / CW, (pos.y - GY) / CH)

    @staticmethod
    def px(cx, cy):
        return (GX + int(cx * CW), GY + int(cy * CH))

    def sent(self):
        b = b"".join(self.out)
        self.out.clear()
        return b


OUTSIDE = (600, 500)

# --- release lost, the pointer comes back: motion completes the drag ---------------------------
print("=== lost release, then motion ===")
w = Wired()
automation.moveTo(w.px(0.1, 0.5))
automation.mouseDown(w.px(0.1, 0.5))
automation.moveTo(w.px(4.9, 0.5))
automation.moveTo(OUTSIDE)            # off the Grid: the layer sees no motion here
automation.mouseUp(OUTSIDE)           # the release the Grid never receives
test("the lost release itself calls nothing", w.sel == [], repr(w.sel))
automation.moveTo(w.px(10.5, 1.5))    # back over the Grid, button up
test("motion after it completes the drag: on_select once, with the text at the last position",
     w.sel == ["hello"], repr(w.sel))
test("the selection stays", w.t.selected_text() == "hello", repr(w.t.selected_text()))
automation.moveTo(w.px(15.5, 1.5))
test("the layer is idle: more motion does not extend the selection",
     w.t.selected_text() == "hello" and w.sel == ["hello"], f"{w.t.selected_text()!r} {w.sel!r}")
automation.mouseDown(w.px(2.5, 1.5))
automation.mouseUp(w.px(2.5, 1.5))
test("a click afterwards clears it and calls nothing", w.t.selected_text() is None and w.sel == ["hello"],
     f"{w.t.selected_text()!r} {w.sel!r}")

# --- release lost, a new press: the old drag completes, then the new one starts ----------------
print("=== lost release, then a press ===")
w = Wired()
automation.moveTo(w.px(0.1, 0.5))
automation.mouseDown(w.px(0.1, 0.5))
automation.moveTo(w.px(4.9, 0.5))
automation.moveTo(OUTSIDE)
automation.mouseUp(OUTSIDE)
automation.mouseDown(w.px(0.1, 1.5))  # straight to a press: no motion over the Grid first
test("the press completes the old drag first", w.sel == ["hello"], repr(w.sel))
test("and then clears it, as any press does", w.t.selected_text() is None, repr(w.t.selected_text()))
automation.moveTo(w.px(5.9, 1.5))
automation.mouseUp(w.px(5.9, 1.5))
test("the new drag starts cleanly from the new press", w.sel == ["hello", "second"], repr(w.sel))
test("and selects its own text", w.t.selected_text() == "second", repr(w.t.selected_text()))

# The same through mouse() alone (no engine events at all): the press is the only proof.
sel = []
t = mcrfpy.TerminalLayer(texture=TEX, grid_size=(20, 4), on_output=lambda b: None)
t.on_select = sel.append
t.write(TEXT)
t.mouse((0.1, 0), B.LEFT, S.PRESSED, mods="")
t.mouse((4.9, 0), mods="")
t.mouse((0.1, 1), B.LEFT, S.PRESSED, mods="")
test("mouse() only: a press during a drag completes it", sel == ["hello"], repr(sel))
t.mouse((5.9, 1), mods="")
t.mouse((5.9, 1), B.LEFT, S.RELEASED, mods="")
test("mouse() only: the new drag selects its own text", sel == ["hello", "second"], repr(sel))

# --- normal drags are unchanged -----------------------------------------------------------------
print("=== normal drag ===")
w = Wired()
automation.moveTo(w.px(0.1, 0.5))
automation.mouseDown(w.px(0.1, 0.5))
automation.moveTo(w.px(4.9, 0.5))
automation.mouseUp(w.px(4.9, 0.5))
test("a release over the Grid: on_select once", w.sel == ["hello"], repr(w.sel))
automation.moveTo(w.px(10.5, 1.5))
automation.moveTo(w.px(12.5, 1.5))
test("no second call from later motion", w.sel == ["hello"], repr(w.sel))
automation.mouseDown(w.px(0.1, 1.5))
test("nor from the next press", w.sel == ["hello"], repr(w.sel))
automation.mouseUp(w.px(0.1, 1.5))

sel = []
t = mcrfpy.TerminalLayer(texture=TEX, grid_size=(20, 4), on_output=lambda b: None)
t.on_select = sel.append
t.write(TEXT)
automation.mouseUp(OUTSIDE)           # an unrelated release the engine saw, before the drag
t.mouse((0.1, 0), B.LEFT, S.PRESSED, mods="")
t.mouse((2.9, 0), mods="")
t.mouse((4.9, 0), mods="")            # plain motion is how a drag's motion arrives: still dragging
test("plain motion during a drag goes on dragging", sel == [] and t.selected_text() == "hello",
     f"{sel!r} {t.selected_text()!r}")
t.mouse((4.9, 0), B.LEFT, S.RELEASED, mods="")
test("mouse() drag and release: on_select once", sel == ["hello"], repr(sel))

# --- the program reports the mouse: Shift+drag is the layer's, so it completes the same way -----
print("=== reporting on ===")
w = Wired(text=REPORT + TEXT)
w.mods = "shift"
automation.moveTo(w.px(0.1, 0.5))
automation.mouseDown(w.px(0.1, 0.5))
automation.moveTo(w.px(4.9, 0.5))
automation.moveTo(OUTSIDE)
automation.mouseUp(OUTSIDE)
automation.moveTo(w.px(10.5, 1.5))
test("a lost Shift+drag release completes on motion", w.sel == ["hello"], repr(w.sel))
test("and the program is sent nothing", w.sent() == b"")

# --- a drag abandoned by a screen switch: its lost release completes nothing --------------------
print("=== abandoned drag ===")
w = Wired()
automation.moveTo(w.px(0.1, 0.5))
automation.mouseDown(w.px(0.1, 0.5))
w.t.write(b"\x1b[?1049h\x1b[HALT SCREEN")
automation.moveTo(w.px(4.9, 0.5))
automation.moveTo(OUTSIDE)
automation.mouseUp(OUTSIDE)
automation.moveTo(w.px(4.9, 0.5))
test("nothing selected, nothing called", w.sel == [] and w.t.selected_text() is None,
     f"{w.sel!r} {w.t.selected_text()!r}")
automation.mouseDown(w.px(0.1, 0.5))
automation.moveTo(w.px(2.9, 0.5))
automation.mouseUp(w.px(2.9, 0.5))
test("and the next drag works", w.sel == ["ALT"], repr(w.sel))

print()
if errors:
    print(f"FAIL: {len(errors)} failed: {errors}")
    sys.exit(1)
print("PASS")
sys.exit(0)
