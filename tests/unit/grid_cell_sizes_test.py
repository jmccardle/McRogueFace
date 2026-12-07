"""#455: non-16 and non-square cells, zoom, stretching: pixels stay exact (docs/grid-cell-sizes.md).

Every texture and render texture the engine draws through is unsmoothed (nearest neighbour), so
whatever the factors, no colour that is not in the source ever appears (no blur). Integer factors
give equal-sized cells; non-integer ones give uneven rows and columns, still with no blur.

Checked here, on a two-colour checker of cells so that every cell edge is visible:
  1. 8x8, 8x16, 16x8, 12x12, 48x48 cells at zoom 1, 2 and 3: each cell is exactly
     (w * zoom) x (h * zoom) pixels at the expected place.
  2. Non-integer zoom (1.5): only the two source colours; cell widths are the two nearest
     whole numbers.
  3. Sprites stretched to the cell: an 8x16 texture in 16x32 data cells (x2), and drawn by a
     view into 4x4 cells (view_cell_size, #454; factors 1/2 and 1/4): exact for x2, colours
     only from the source when shrinking.
  4. Camera rotation 90 with 8x16 cells: a cell is 16x8 on screen; a click finds it.
  5. Through a cached Frame and a Grid shader: still only the source colours.
  6. The camera in non-square cells: center_camera((2.5, 1.5)) centres on (20, 24) for 8x16.
"""
import os
import sys
import tempfile
import warnings

import mcrfpy
from mcrfpy import automation

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "regression"))
from _png import read_png  # noqa: E402

CROP = (1024, 768)
TMPDIR = tempfile.mkdtemp(prefix="mcrf455_")
failures = []
A, B, BG = (230, 40, 40), (40, 40, 230), (0, 0, 0)


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


class Shot:
    def __init__(self, name):
        path = os.path.join(TMPDIR, name + ".png")
        automation.screenshot(path)
        self.w, self.h, self.ch, self.px = read_png(path, *CROP)

    def rgb(self, x, y):
        i = (y * self.w + x) * self.ch
        return tuple(self.px[i:i + 3])

    def colours(self, region):
        x0, y0, x1, y1 = region
        return {self.rgb(x, y) for y in range(y0, y1) for x in range(x0, x1)}

    def runs(self, y, x0, x1):
        """Lengths of runs of one colour along row y."""
        out, cur, n = [], None, 0
        for x in range(x0, x1):
            c = self.rgb(x, y)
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
    rows = []
    for _ in range(ch):
        rows.append(bytes(A + (255,)) * cw + bytes(B + (255,)) * cw)
    return mcrfpy.Texture.from_bytes(b"".join(rows), 2 * cw, ch, cw, ch, name=name)


def checker(grid, w, h):
    lay = grid.layer("tilesprite") if hasattr(grid, "layer") else grid.grid_data.layer("tilesprite")
    for y in range(h):
        for x in range(w):
            lay.set((x, y), (x + y) % 2)


def scene(name):
    s = mcrfpy.Scene(name)
    s.activate()
    s.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=BG))
    return s


GX, GY, CW, CH = 4, 3, 10, 10   # grid of 4x3 cells, at (10, 10)

# ---------------------------------------------------------------------------
print("1. cell sizes x integer zoom: every cell exact")
for cw, ch in ((8, 8), (8, 16), (16, 8), (12, 12), (48, 48)):
    for zoom in (1, 2, 3):
        tag = "%dx%d@%d" % (cw, ch, zoom)
        sc = scene("s455_" + tag.replace("@", "_"))
        tex = sheet(cw, ch, "<%s>" % tag)
        g = mcrfpy.Grid(grid_size=(GX, GY), texture=tex, pos=(CW, CH), parent=sc)
        g.zoom = zoom
        g.size = (GX * cw * zoom, GY * ch * zoom)
        checker(g, GX, GY)
        s = Shot("int_" + tag)
        region = (CW, CH, CW + GX * cw * zoom, CH + GY * ch * zoom)
        check(s.colours(region) == {A, B}, "%s: only the two source colours" % tag)
        row = s.runs(CH + ch * zoom // 2, region[0], region[2])
        check(row == [cw * zoom] * GX, "%s: each cell is %d px wide (runs %s)" % (tag, cw * zoom, row))
        colrun = []
        cur, n = None, 0
        for y in range(region[1], region[3]):
            c = s.rgb(CW + cw * zoom // 2, y)
            if c == cur:
                n += 1
            else:
                if cur is not None:
                    colrun.append(n)
                cur, n = c, 1
        colrun.append(n)
        check(colrun == [ch * zoom] * GY, "%s: each cell is %d px tall (runs %s)" % (tag, ch * zoom, colrun))

# ---------------------------------------------------------------------------
print("2. non-integer zoom: uneven, never blurred")
sc = scene("s455_frac")
tex = sheet(8, 8, "<frac>")
g = mcrfpy.Grid(grid_size=(8, 2), texture=tex, pos=(10, 10), parent=sc)
g.zoom = 1.5
g.size = (8 * 12, 2 * 12)
checker(g, 8, 2)
s = Shot("frac")
check(s.colours((10, 10, 10 + 96, 10 + 24)) == {A, B}, "zoom 1.5: only the two source colours")
row = s.runs(15, 10, 10 + 96)
check(set(row) <= {12} or set(row) <= {11, 12, 13}, "zoom 1.5: cell widths are whole pixels near 12 (%s)" % row)

# ---------------------------------------------------------------------------
print("3. sprites stretched to the cell")
sc = scene("s455_stretch")
tex = sheet(8, 16, "<tall>")
data = mcrfpy.GridData(grid_size=(4, 2), texture=tex)
data.cell_size = (16, 32)                       # x2 on both axes
checker(data, 4, 2)
big = mcrfpy.GridView(grid=data, pos=(10, 10), parent=sc)
with warnings.catch_warnings():
    warnings.simplefilter("ignore", mcrfpy.TextureWarning)
    mini = mcrfpy.GridView(grid=data, pos=(200, 10), view_cell_size=(4, 4), parent=sc)
s = Shot("stretch")
check(tuple(big.size) == (64, 64), "data cell_size 16x32: the view shows 64x64 (%s)" % (tuple(big.size),))
check(s.runs(20, 10, 74) == [16] * 4, "x2 stretch: each sprite fills its 16-px-wide cell (%s)" % s.runs(20, 10, 74))
check(s.colours((10, 10, 74, 74)) == {A, B}, "x2 stretch: only the source colours")
check(tuple(mini.size) == (16, 8), "view_cell_size 4x4: the minimap is 16x8 (%s)" % (tuple(mini.size),))
check(s.colours((200, 10, 216, 18)) == {A, B}, "1/2 x 1/4 shrink: only the source colours (no blur)")
check(s.runs(12, 200, 216) == [4] * 4, "1/2 x 1/4 shrink: 4-px cells (%s)" % s.runs(12, 200, 216))

# ---------------------------------------------------------------------------
print("4. camera rotation 90 with 8x16 cells")
sc = scene("s455_rot")
tex = sheet(8, 16, "<rot>")
g = mcrfpy.Grid(grid_size=(4, 4), texture=tex, pos=(100, 100), size=(64, 64), parent=sc)
checker(g, 4, 4)
g.center = (16, 32)            # the middle of the 32x64 map
g.camera_rotation = 90
s = Shot("rot")
region = (100 + 16, 100, 100 + 48, 100 + 64)   # the rotated map is 64 wide, 32 tall, centred
check(s.colours((100, 100 + 16, 164, 100 + 48)) == {A, B}, "rotated: only the source colours")
check(s.runs(100 + 20, 100, 164) == [16] * 4, "rotated 90: an 8x16 cell is 16 px wide on screen (%s)"
      % s.runs(100 + 20, 100, 164))
clicked = []
g.on_cell_click = lambda pos, button, action: clicked.append((int(pos.x), int(pos.y)))
automation.click((100 + 4, 100 + 16 + 4))      # top-left of the rotated map
# rotated 90 clockwise, the map's bottom-left cell (0, 3) is at the screen's top-left
check(clicked[:1] == [(0, 3)], "rotated: the click finds cell (0, 3) (%s)" % clicked[:1])

# ---------------------------------------------------------------------------
print("5. through a cached Frame and a Grid shader")
sc = scene("s455_paths")
tex = sheet(8, 16, "<paths>")
holder = mcrfpy.Frame(pos=(10, 10), size=(200, 100), fill_color=BG, cache_subtree=True)
sc.children.append(holder)
g = mcrfpy.Grid(grid_size=(4, 2), texture=tex, pos=(0, 0), parent=holder)
g.zoom = 2
g.size = (64, 64)
checker(g, 4, 2)
g2 = mcrfpy.Grid(grid_size=(4, 2), texture=tex, pos=(300, 10), parent=sc)
checker(g2, 4, 2)
g2.zoom = 3
g2.size = (96, 96)
g2.shader = mcrfpy.Shader("uniform sampler2D texture; void main() { "
                          "gl_FragColor = texture2D(texture, gl_TexCoord[0].xy) * gl_Color; }")
s = Shot("paths")
check(s.colours((10, 10, 74, 74)) == {A, B}, "inside a cache_subtree Frame: only the source colours")
check(s.colours((300, 10, 396, 106)) == {A, B}, "through a shader: only the source colours")
check(s.runs(20, 300, 396) == [24] * 4, "through a shader at zoom 3: 24-px cells (%s)" % s.runs(20, 300, 396))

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
