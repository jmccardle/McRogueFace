"""#455: non-16 and non-square cells, zoom, stretching: pixels stay exact (docs/grid-cell-sizes.md).

Every texture and render texture the engine draws through is unsmoothed (nearest neighbour), so
whatever the factors, no colour that is not in the source ever appears (no blur). Integer factors
give equal-sized cells; non-integer ones give uneven rows and columns, still with no blur.

Each grid shows a two-colour checker of cells, so every cell edge is visible. A blurred edge would
show a third colour on the rows and columns through the cell centres, which cross every vertical
and horizontal edge; the run lengths along them are the cell sizes on screen.
  1. 8x8, 8x16, 16x8, 12x12, 48x48 cells at zoom 1 and 2 (and 3 for 8x16): every cell is
     exactly (w * zoom) x (h * zoom) pixels.
  2. Non-integer zoom (1.5): only the two source colours; cell widths are whole pixels near 12.
  3. Sprites stretched to the cell: an 8x16 texture in 16x32 data cells (x2), and drawn by a
     view into 4x4 cells (view_cell_size, #454; factors 1/2 and 1/4).
  4. Camera rotation 90 with 8x16 cells: a cell is 16 px wide on screen; a click finds it.
  5. Through a cached Frame and a Grid shader: still only the source colours.
  6. The camera in non-square cells: center_camera((2.5, 1.5)) centres on (20, 24) for 8x16.
Two screenshots in all: the test runs under the debug build's 10 s budget.
"""
import os
import sys
import tempfile

import mcrfpy
from mcrfpy import automation

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "regression"))
from _png import read_png  # noqa: E402

TMPDIR = tempfile.mkdtemp(prefix="mcrf455_")
failures = []
A, B, BG = (230, 40, 40), (40, 40, 230), (0, 0, 0)


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


class Shot:
    def __init__(self, name, crop):
        path = os.path.join(TMPDIR, name + ".png")
        automation.screenshot(path)
        self.w, self.h, self.ch, self.px = read_png(path, *crop)

    def rgb(self, x, y):
        i = (y * self.w + x) * self.ch
        return tuple(self.px[i:i + 3])

    def row(self, y, x0, x1):
        return [self.rgb(x, y) for x in range(x0, x1)]

    def col(self, x, y0, y1):
        return [self.rgb(x, y) for y in range(y0, y1)]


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


def sheet(cw, ch, name):
    """Two sprites, solid A and solid B."""
    rows = [bytes(A + (255,)) * cw + bytes(B + (255,)) * cw for _ in range(ch)]
    return mcrfpy.Texture.from_bytes(b"".join(rows), 2 * cw, ch, cw, ch, name=name)


def checker(layer, w, h):
    for y in range(h):
        for x in range(w):
            layer.set((x, y), (x + y) % 2)


def scene(name):
    s = mcrfpy.Scene(name)
    s.activate()
    s.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=BG))
    return s


def lines_through(shot, x0, y0, nx, ny, w, h):
    """Rows through each cell row's centre and columns through each cell column's centre."""
    rows = [shot.row(y0 + j * h + h // 2, x0, x0 + nx * w) for j in range(ny)]
    cols = [shot.col(x0 + i * w + w // 2, y0, y0 + ny * h) for i in range(nx)]
    return rows, cols


# ---------------------------------------------------------------------------
print("1. cell sizes x integer zoom: every cell exact")
NX, NY = 4, 3
cases = [(8, 8, 1), (8, 8, 2), (8, 16, 1), (8, 16, 2), (8, 16, 3), (16, 8, 1), (16, 8, 2),
         (12, 12, 1), (12, 12, 2), (48, 48, 1), (48, 48, 2)]
sc = scene("s455_int")
placed, x, y, shelf = [], 4, 4, 0
for cw, ch, zoom in cases:
    w, h = NX * cw * zoom, NY * ch * zoom
    if x + w > 1020:
        x, y, shelf = 4, y + shelf + 4, 0
    g = mcrfpy.Grid(grid_size=(NX, NY), texture=sheet(cw, ch, "<%dx%d>" % (cw, ch)), pos=(x, y), parent=sc)
    g.zoom = zoom
    g.size = (w, h)
    checker(g.layer("tilesprite"), NX, NY)
    placed.append((cw, ch, zoom, x, y))
    x += w + 4
    shelf = max(shelf, h)
s = Shot("int", (1024, y + shelf + 4))
for cw, ch, zoom, gx, gy in placed:
    tag = "%dx%d@%d" % (cw, ch, zoom)
    rows, cols = lines_through(s, gx, gy, NX, NY, cw * zoom, ch * zoom)
    seen = set(c for line in rows + cols for c in line)
    check(seen == {A, B}, "%s: only the two source colours (%s)" % (tag, sorted(seen - {A, B})[:3]))
    check(all(runs(r) == [cw * zoom] * NX for r in rows), "%s: every cell is %d px wide (%s)"
          % (tag, cw * zoom, runs(rows[0])))
    check(all(runs(c) == [ch * zoom] * NY for c in cols), "%s: every cell is %d px tall (%s)"
          % (tag, ch * zoom, runs(cols[0])))

# ---------------------------------------------------------------------------
print("2-5. non-integer zoom, stretching, rotation, cached and shader paths")
sc = scene("s455_paths")
# 2. zoom 1.5 on 8x8 cells
frac = mcrfpy.Grid(grid_size=(8, 2), texture=sheet(8, 8, "<frac>"), pos=(10, 10), parent=sc)
frac.zoom = 1.5
frac.size = (96, 24)
checker(frac.layer("tilesprite"), 8, 2)
# 3. an 8x16 texture in 16x32 data cells (x2), and the same data in a 4x4-cell view
tall = sheet(8, 16, "<tall>")
data = mcrfpy.GridData(grid_size=(4, 2), texture=tall)
data.cell_size = (16, 32)
checker(data.layer("tilesprite"), 4, 2)
big = mcrfpy.GridView(grid=data, pos=(120, 10), parent=sc)
mini = mcrfpy.GridView(grid=data, pos=(200, 10), view_cell_size=(4, 4), parent=sc)
# 4. rotation 90 with 8x16 cells: the 32x64 map, centred in a 64x64 view, turns to 64x32
rot = mcrfpy.Grid(grid_size=(4, 4), texture=tall, pos=(240, 10), size=(64, 64), parent=sc)
checker(rot.layer("tilesprite"), 4, 4)
rot.center = (16, 32)
rot.camera_rotation = 90
# 5. inside a cache_subtree Frame (zoom 2), and through a shader (zoom 3)
holder = mcrfpy.Frame(pos=(320, 10), size=(64, 64), fill_color=BG, cache_subtree=True, parent=sc)
cached = mcrfpy.Grid(grid_size=(4, 2), texture=tall, pos=(0, 0), size=(64, 64), parent=holder)
cached.zoom = 2
checker(cached.layer("tilesprite"), 4, 2)
shaded = mcrfpy.Grid(grid_size=(4, 2), texture=tall, pos=(400, 10), size=(96, 96), parent=sc)
shaded.zoom = 3
checker(shaded.layer("tilesprite"), 4, 2)
shaded.shader = mcrfpy.Shader("uniform sampler2D texture; void main() { "
                              "gl_FragColor = texture2D(texture, gl_TexCoord[0].xy) * gl_Color; }")
s = Shot("paths", (512, 120))

line = s.row(15, 10, 106)
check(set(line) == {A, B}, "zoom 1.5: only the two source colours")
check(sum(runs(line)) == 96 and set(runs(line)) <= {11, 12, 13},
      "zoom 1.5: whole-pixel cells near 12 px (%s)" % runs(line))

check(tuple(big.size) == (64, 64), "data cell_size 16x32: the view shows 64x64 (%s)" % (tuple(big.size),))
rows, cols = lines_through(s, 120, 10, 4, 2, 16, 32)
check(set(c for l in rows + cols for c in l) == {A, B}, "x2 stretch: only the source colours")
check(all(runs(r) == [16] * 4 for r in rows) and all(runs(c) == [32] * 2 for c in cols),
      "x2 stretch: each sprite fills its 16x32 cell (%s, %s)" % (runs(rows[0]), runs(cols[0])))
check(tuple(mini.size) == (16, 8), "view_cell_size 4x4: the view is 16x8 (%s)" % (tuple(mini.size),))
rows, cols = lines_through(s, 200, 10, 4, 2, 4, 4)
check(set(c for l in rows + cols for c in l) == {A, B}, "1/2 x 1/4 shrink: only the source colours")
check(all(runs(r) == [4] * 4 for r in rows), "1/2 x 1/4 shrink: 4-px cells (%s)" % runs(rows[0]))

line = s.row(10 + 24, 240, 304)
check(set(line) == {A, B}, "rotated 90: only the source colours")
check(runs(line) == [16] * 4, "rotated 90: an 8x16 cell is 16 px wide on screen (%s)" % runs(line))
clicked = []
rot.on_cell_click = lambda pos, button, action: clicked.append((int(pos.x), int(pos.y)))
automation.click((240 + 4, 10 + 16 + 4))
# rotated 90 clockwise, the map's bottom-left cell (0, 3) is at the screen's top-left
check(clicked[:1] == [(0, 3)], "rotated: the click finds cell (0, 3) (%s)" % clicked[:1])

rows, cols = lines_through(s, 320, 10, 4, 2, 16, 32)
check(set(c for l in rows + cols for c in l) == {A, B}, "inside a cache_subtree Frame: only the source colours")
line = s.row(20, 400, 496)
check(set(line) == {A, B}, "through a shader: only the source colours")
check(runs(line) == [24] * 4, "through a shader at zoom 3: 24-px cells (%s)" % runs(line))

# ---------------------------------------------------------------------------
print("6. the camera in non-square cells")
g = mcrfpy.Grid(grid_size=(5, 3), texture=sheet(8, 16, "<cam>"), pos=(0, 0), size=(40, 48))
g.center_camera((2.5, 1.5))
check(tuple(g.center) == (20, 24), "8x16: center_camera((2.5, 1.5)) is (20, 24) px (%s)" % (tuple(g.center),))

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
