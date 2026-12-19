"""#730 (plan-730 §3.2, audit A8): TerminalLayer.ignore_colors draws every cell in the default
colours while the cells keep their own, so switching it back restores them (the colour toggle of
the console's scrollback, TextArea(log=True).color).

A Grid whose cells are the atlas's cells (1:1) over a blue ColorLayer; screenshots are read back
with tests/regression/_png.py. A full block in a cell shows its foreground; a space shows its
background. Default colours: foreground white, background unset (not drawn: the blue shows).
"""
import atexit
import os
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "regression"))
import _png  # noqa: E402
import mcrfpy  # noqa: E402
from mcrfpy import automation  # noqa: E402

errors = []
TMP = tempfile.mkdtemp(prefix="mcrf730_ic_")
atexit.register(shutil.rmtree, TMP, True)


def test(name, cond, msg=""):
    print(("  PASS: " if cond else "  FAIL: ") + name + ("" if cond else f" {msg}"))
    if not cond:
        errors.append(f"{name} {msg}")


FONT = mcrfpy.Font("assets/McRogueFaceMono-Regular.ttf")
TEX = mcrfpy.Texture.from_font(FONT, 16, codepoints=[(0x20, 0x7E), (0x2500, 0x259F)])
CW, CH = TEX.sprite_width, TEX.sprite_height
FULL = "\u2588"
BLUE, WHITE, RED = (0, 0, 255), (255, 255, 255), (255, 0, 0)
COLS, ROWS = 8, 2

sc = mcrfpy.Scene("t730_ignore_colors")
term = mcrfpy.TerminalLayer(texture=TEX, z_index=1)
term.show_cursor = False   # the cursor is drawn over the cells; these checks read the cells
bg = mcrfpy.ColorLayer(z_index=-3, name="bg")
g = mcrfpy.Grid(grid_size=(COLS, ROWS), pos=(0, 0), size=(COLS * CW, ROWS * CH), texture=TEX, layers=[bg, term])
g.center = (COLS * CW / 2, ROWS * CH / 2)
bg.fill(mcrfpy.Color(*BLUE))
sc.children.append(g)
mcrfpy.current_scene = sc

# cell 0: red truecolour block; cell 1: palette-green block (SGR 32); cell 2: a space on a red
# background; cell 3: a default-colour block; cell 4: an inverse default block (white bg).
term.print(FULL, pos=(0, 0), fg=(255, 0, 0))
term.write("\x1b[1;2H\x1b[32m" + FULL + "\x1b[0m")
term.print(" ", pos=(2, 0), bg=(255, 0, 0))
term.print(FULL, pos=(3, 0))
term.print(" ", pos=(4, 0), inverse=True)
_p2 = term.palette[2]
GREEN = (_p2.r, _p2.g, _p2.b)

_n = [0]


def shot():
    _n[0] += 1
    path = os.path.join(TMP, f"s{_n[0]}.png")
    automation.screenshot(path)
    return _png.read_png(path, crop_w=COLS * CW, crop_h=ROWS * CH)


def centre(img, cx, cy):
    w, h, ch, data = img
    x, y = cx * CW + CW // 2, cy * CH + CH // 2
    i = (y * w + x) * ch
    return tuple(data[i:i + 3])


test("ignore_colors defaults to False", term.ignore_colors is False, repr(term.ignore_colors))
img = shot()
test("colours on: truecolour fg drawn", centre(img, 0, 0) == RED, centre(img, 0, 0))
test("colours on: palette fg drawn", centre(img, 1, 0) == GREEN, f"{centre(img, 1, 0)} vs {GREEN}")
test("colours on: bg drawn", centre(img, 2, 0) == RED, centre(img, 2, 0))
test("colours on: default fg is white", centre(img, 3, 0) == WHITE, centre(img, 3, 0))
test("colours on: inverse default cell", centre(img, 4, 0) == WHITE, centre(img, 4, 0))
repaints = term.chunk_repaints

term.ignore_colors = True
test("ignore_colors reads back True", term.ignore_colors is True)
img = shot()
test("colours off: truecolour fg is the default fg", centre(img, 0, 0) == WHITE, centre(img, 0, 0))
test("colours off: palette fg is the default fg", centre(img, 1, 0) == WHITE, centre(img, 1, 0))
test("colours off: bg is the default bg (unset: not drawn)", centre(img, 2, 0) == BLUE, centre(img, 2, 0))
test("colours off: default cells unchanged", centre(img, 3, 0) == WHITE, centre(img, 3, 0))
test("colours off: inverse (an attribute) still swaps the defaults", centre(img, 4, 0) == WHITE,
     centre(img, 4, 0))
test("toggling repaints the chunks", term.chunk_repaints > repaints, f"{term.chunk_repaints} vs {repaints}")

# Output written while colours are off keeps its colours too.
term.print(FULL, pos=(5, 0), fg=(255, 0, 0))
img = shot()
test("colours off: new output drawn in the default fg", centre(img, 5, 0) == WHITE, centre(img, 5, 0))

term.background = mcrfpy.Color(0, 0, 0)
img = shot()
test("colours off with a background set: bg cell is that background", centre(img, 2, 0) == (0, 0, 0),
     centre(img, 2, 0))
term.background = None

term.ignore_colors = False
img = shot()
test("colours back on: truecolour fg restored", centre(img, 0, 0) == RED, centre(img, 0, 0))
test("colours back on: palette fg restored", centre(img, 1, 0) == GREEN, centre(img, 1, 0))
test("colours back on: bg restored", centre(img, 2, 0) == RED, centre(img, 2, 0))
test("colours back on: output written while off has its colour", centre(img, 5, 0) == RED, centre(img, 5, 0))

try:
    del term.ignore_colors
    test("deleting ignore_colors raises", False)
except TypeError:
    test("deleting ignore_colors raises TypeError", True)

if errors:
    print(f"FAIL: {len(errors)} check(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
