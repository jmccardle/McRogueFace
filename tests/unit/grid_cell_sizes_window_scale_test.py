"""#455: the window scale, the last factor of the clean-pixel chain (docs/grid-cell-sizes.md).

A screenshot is the window's frame (1024x768 headless, whatever game_resolution says), so it
shows what Window.scaling_mode does to the game view. A grid of 8x16 cells (non-square), a two-colour checker,
fills the game view from (0, 0); each case sets game_resolution and scaling_mode and reads the
window's pixels through every cell row and column:
  * fit x2 (512x384), fit x4 (256x192): every cell exactly 16x32 / 32x64 window pixels;
  * center (512x384): 1:1, every cell 8x16, the game view at (256, 192);
  * stretch (512x256 in 1024x768: x2 across, x3 down): every cell 16x48;
  * zoom 2 under fit x2: the factors multiply, every cell 32x64;
  * fit x2.56 (400x300): only the two source colours (no blur), cells 20 or 21 px wide and
    40 or 41 px tall, summing to the scaled grid exactly.
"""
import os
import sys
import tempfile

import mcrfpy
from mcrfpy import automation

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "regression"))
from _png import read_png  # noqa: E402

TMPDIR = tempfile.mkdtemp(prefix="mcrf455w_")
CROP = (320, 340)   # every case's grid lies inside the top-left 320x340

W, H = 1024, 768   # the headless window's size: the premise of every offset below
assert tuple(mcrfpy.window.resolution) == (W, H), tuple(mcrfpy.window.resolution)
A, B = (230, 40, 40), (40, 40, 230)
CW, CH = 8, 16
failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def runs(line):
    out, cur, n = [], None, 0
    for c in line:
        if c == cur:
            n += 1
        else:
            if cur is not None:
                out.append(n)
            cur, n = c, 1
    out.append(n)
    return out


class Frame:
    n = 0

    def __init__(self):
        Frame.n += 1
        path = os.path.join(TMPDIR, "s%d.png" % Frame.n)
        automation.screenshot(path)
        with open(path, "rb") as f:
            ihdr = f.read(24)[16:24]   # the PNG's IHDR: full width and height
        size = (int.from_bytes(ihdr[:4], "big"), int.from_bytes(ihdr[4:], "big"))
        assert size == (W, H), "the shot is the %dx%d window frame, not %r" % (W, H, size)
        self.w, _, self.ch, self.b = read_png(path, *CROP)

    def rgb(self, x, y):
        i = (y * self.w + x) * self.ch
        return tuple(self.b[i:i + 3])

    def row(self, y, x0, x1):
        return [self.rgb(x, y) for x in range(x0, x1)]

    def col(self, x, y0, y1):
        return [self.rgb(x, y) for y in range(y0, y1)]


rows_ = [bytes(A + (255,)) * CW + bytes(B + (255,)) * CW for _ in range(CH)]
tex = mcrfpy.Texture.from_bytes(b"".join(rows_), 2 * CW, CH, CW, CH, name="<8x16>")
NX, NY = 6, 3
grid = mcrfpy.Grid(grid_size=(NX, NY), texture=tex, pos=(0, 0))
layer = grid.layer("tilesprite")
for y in range(NY):
    for x in range(NX):
        layer.set((x, y), (x + y) % 2)
scene = mcrfpy.Scene("s455_window")
scene.children.append(grid)
mcrfpy.current_scene = scene
win = mcrfpy.window


def case(tag, game, mode, zoom, sx, sy, ox=0, oy=0):
    """The grid's cells must be CW*zoom*sx by CH*zoom*sy window pixels, from (ox, oy)."""
    win.game_resolution = game
    win.scaling_mode = mode
    grid.zoom = zoom
    grid.size = (NX * CW * zoom, NY * CH * zoom)
    cw, ch = CW * zoom * sx, CH * zoom * sy
    f = Frame()
    rows = [f.row(oy + j * ch + ch // 2, ox, ox + NX * cw) for j in range(NY)]
    cols = [f.col(ox + i * cw + cw // 2, oy, oy + NY * ch) for i in range(NX)]
    seen = set(c for line in rows + cols for c in line)
    check(seen == {A, B}, "%s: only the two source colours (%s)" % (tag, sorted(seen - {A, B})[:3]))
    check(all(runs(r) == [cw] * NX for r in rows), "%s: every cell is %d px wide (%s)" % (tag, cw, runs(rows[0])))
    check(all(runs(c) == [ch] * NY for c in cols), "%s: every cell is %d px tall (%s)" % (tag, ch, runs(cols[0])))


print("integer window scales")
check(win.scaling_mode == "fit", "the default scaling_mode is fit (%r)" % win.scaling_mode)
case("fit x2", (512, 384), "fit", 1, 2, 2)
case("fit x4", (256, 192), "fit", 1, 4, 4)
case("center", (512, 384), "center", 1, 1, 1, ox=256, oy=192)
case("stretch x2/x3", (512, 256), "stretch", 1, 2, 3)
case("zoom 2 under fit x2", (512, 384), "fit", 2, 2, 2)

print("a non-integer window scale")
win.game_resolution = (400, 300)   # 1024 / 400 = 768 / 300 = 2.56
win.scaling_mode = "fit"
grid.zoom = 1
grid.size = (NX * CW, NY * CH)
f = Frame()
gw, gh = round(NX * CW * 2.56), round(NY * CH * 2.56)   # 122.88 -> 123, 122.88 -> 123
rows = [f.row(int((j + 0.5) * CH * 2.56), 0, gw + 8) for j in range(NY)]
cols = [f.col(int((i + 0.5) * CW * 2.56), 0, gh + 8) for i in range(NX)]
grid_rows = [r[:gw - 1] for r in rows]
grid_cols = [c[:gh - 1] for c in cols]
seen = set(c for line in grid_rows + grid_cols for c in line)
check(seen == {A, B}, "fit x2.56: only the two source colours, no blur (%s)" % sorted(seen - {A, B})[:3])
widths = runs(grid_rows[0])[:-1]    # whole cells; the last run is cut at the grid's edge
heights = runs(grid_cols[0])[:-1]
check(widths and set(widths) <= {20, 21}, "fit x2.56: whole-pixel cells 20 or 21 px wide (%s)" % widths)
check(heights and set(heights) <= {40, 41}, "fit x2.56: whole-pixel cells 40 or 41 px tall (%s)" % heights)
check(len(set(widths)) == 2, "fit x2.56: uneven widths, as the guide says (%s)" % widths)

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
