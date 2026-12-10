"""Regression test for #454 (the GridView level): a view's own texture and render cell size.

Decided (R3, 2026-12-07): GridView.texture and GridView.cell_size stay the GridData's, read and
written straight through. The view-level overrides have their own names:
  - view_texture (Texture | None): drawn by everything in the view that has no texture of its
    own, instead of the GridData's. None (the default) inherits the data's.
  - view_cell_size ((w, h) | None): the cell size the view draws at. None inherits.
  - render_cell_size (read-only): the cell size the view draws at -- view_cell_size, else
    view_texture's sprite size, else the data's cell size.

Textures resolve when drawn: own -> view_texture -> GridData.texture -> mcrfpy.default_texture
(assigned to the GridData, with a TextureWarning, only when there is none anywhere). Sprites
stretch to the render cell size; the camera, the default view size and hit testing are in the
view's pixels. A view with a view_texture drawing a GridData with a different texture warns once
(TextureWarning): case A (same file and size: loaded twice, share one) or case B (overrides).
Worked example from the issue: a minimap over the main view's data.
"""
import os
import sys
import tempfile
import warnings

import mcrfpy
from mcrfpy import automation

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _png import read_png  # noqa: E402

CROP = (400, 260)
TMPDIR = tempfile.mkdtemp(prefix="mcrf454v_")
failures = []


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

    def bbox(self, rgb, region):
        x0, y0, x1, y1 = region
        xs, ys, n = [], [], 0
        for y in range(y0, y1):
            for x in range(x0, x1):
                if self.rgb(x, y) == rgb:
                    xs.append(x)
                    ys.append(y)
                    n += 1
        if not n:
            return None, 0
        return (min(xs), min(ys), max(xs) + 1, max(ys) + 1), n


def solid_sheet(cw, ch, colors, name):
    rows = []
    for _ in range(ch):
        row = b""
        for r, g, b in colors:
            row += bytes([r, g, b, 255]) * cw
        rows.append(row)
    return mcrfpy.Texture.from_bytes(b"".join(rows), cw * len(colors), ch, cw, ch, name=name)


def texture_warnings(fn):
    with warnings.catch_warnings(record=True) as caught:
        warnings.simplefilter("always")
        fn()
        return [str(w.message) for w in caught if issubclass(w.category, mcrfpy.TextureWarning)]


GREEN, YELLOW, BLUE, WHITE, RED, BLACK = (0, 200, 0), (230, 230, 0), (0, 0, 220), (250, 250, 250), (255, 0, 0), (0, 0, 0)
biome = solid_sheet(16, 16, [GREEN, YELLOW], "<biome>")
contrast = solid_sheet(8, 16, [WHITE, RED], "<contrast>")      # non-square, a different size
own = solid_sheet(16, 16, [BLUE], "<own>")

# ---------------------------------------------------------------------------
print("1. the Python surface (R3)")
scene = mcrfpy.Scene("s454v_api")
scene.activate()
g = mcrfpy.Grid(grid_size=(4, 3), texture=biome, pos=(0, 0), parent=scene)
check(g.texture is biome and g.grid_data.texture is biome, "Grid(texture=t).texture is t (the data's)")
check(g.view_texture is None and g.view_cell_size is None, "no view-level overrides by default")
check(tuple(g.render_cell_size) == (16, 16), "render_cell_size follows the data: %s" % (tuple(g.render_cell_size),))
for name in ("view_texture", "view_cell_size", "render_cell_size"):
    check(name in dir(mcrfpy.GridView), "%s is a GridView property" % name)
try:
    g.render_cell_size = (4, 4)
    check(False, "render_cell_size is read-only")
except AttributeError:
    check(True, "render_cell_size is read-only")
g.view_texture = contrast
check(g.view_texture is contrast and g.texture is biome, "view_texture is the view's; texture stays the data's")
check(tuple(g.render_cell_size) == (8, 16), "render_cell_size follows view_texture: %s" % (tuple(g.render_cell_size),))
g.view_cell_size = (4, 4)
check(tuple(g.view_cell_size) == (4, 4) and tuple(g.render_cell_size) == (4, 4), "view_cell_size wins")
check(tuple(g.grid_data.cell_size) == (16, 16), "the data's cell size is unchanged")
g.view_cell_size = None
g.view_texture = None
check(tuple(g.render_cell_size) == (16, 16), "None inherits again")
for bad, exc in (((0, 4), ValueError), ((4.5, 4), ValueError), ((-1, 4), ValueError), ("big", TypeError)):
    try:
        g.view_cell_size = bad
        check(False, "view_cell_size = %r raises %s" % (bad, exc.__name__))
    except exc:
        check(True, "view_cell_size = %r raises %s" % (bad, exc.__name__))
try:
    g.view_texture = 5
    check(False, "view_texture = 5 raises TypeError")
except TypeError:
    check(True, "view_texture = 5 raises TypeError")
v = mcrfpy.GridView(grid=g.grid_data, view_texture=contrast, view_cell_size=(4, 4))
check(v.view_texture is contrast and tuple(v.view_cell_size) == (4, 4), "constructor kwargs")
check(tuple(v.size) == (16, 12), "a view with no size shows the whole map at its render cell size: %s" % (tuple(v.size),))

# ---------------------------------------------------------------------------
print("2. the minimap: one GridData, two views")
scene = mcrfpy.Scene("s454v_minimap")
scene.activate()
data = mcrfpy.GridData(grid_size=(6, 4), texture=biome)
ground = data.layer("tilesprite")
ground.fill(0)
ground.set((5, 3), 1)
marker = mcrfpy.TileLayer(name="marker", z_index=1, texture=own)
data.add_layer(marker)
marker.set((0, 0), 0)
hero = mcrfpy.Entity((2, 1), grid=data, sprite_index=1)       # inherits

MX, MY = 20, 20       # main view: 16x16 cells, 96x64
main = mcrfpy.GridView(grid=data, pos=(MX, MY), parent=scene)
NX, NY = 200, 20      # minimap: contrast texture drawn into 4x4 cells, 24x16
mini = mcrfpy.GridView(grid=data, pos=(NX, NY), view_texture=contrast, view_cell_size=(4, 4), parent=scene)
check(tuple(main.size) == (96, 64) and tuple(mini.size) == (24, 16), "default sizes: %s %s" % (tuple(main.size), tuple(mini.size)))

msgs = texture_warnings(lambda: Shot("minimap_warm"))
check(len(msgs) == 1, "the minimap's view_texture warns once (case B): %d" % len(msgs))
s = Shot("minimap")
check(s.rgb(MX + 16 * 1 + 8, MY + 8) == GREEN, "main view: ground draws with the data's texture")
check(s.rgb(MX + 16 * 2 + 8, MY + 16 + 8) == YELLOW, "main view: the entity draws with the data's texture")
check(s.rgb(MX + 16 * 5 + 8, MY + 16 * 3 + 8) == YELLOW, "main view: tile 1")
check(s.rgb(MX + 8, MY + 8) == BLUE, "main view: an own-texture layer draws its own")
check(s.rgb(NX + 4 * 1 + 2, NY + 2) == WHITE, "minimap: the ground draws with view_texture")
check(s.rgb(NX + 2, NY + 2) == BLUE, "minimap: an own-texture layer still draws its own")
box, n = s.bbox(RED, (NX, NY, NX + 24, NY + 16))
# tile 1 at (5, 3) and the entity at (2, 1), both red in the contrast sheet, each exactly 4x4
check(n == 32, "minimap: red tile and entity cover 2 x 4x4 pixels (got %d)" % n)
check(s.bbox(RED, (NX + 20, NY + 12, NX + 24, NY + 16)) == ((NX + 20, NY + 12, NX + 24, NY + 16), 16),
      "minimap: the 8x16 sprite is stretched into its 4x4 cell exactly")
check(s.bbox(RED, (NX + 8, NY + 4, NX + 12, NY + 8)) == ((NX + 8, NY + 4, NX + 12, NY + 8), 16),
      "minimap: the inheriting entity is drawn in its 4x4 cell")
check(s.bbox(GREEN, (MX, MY, MX + 96, MY + 64))[1] == 16 * 16 * (6 * 4 - 3),
      "main view: still 16x16 cells after the minimap drew the same layer at 4x4")

# hit testing and the camera are in the view's pixels
clicked = []
mini.on_cell_click = lambda pos, button, action: clicked.append((int(pos.x), int(pos.y)))
automation.click((NX + 4 * 3 + 1, NY + 4 * 2 + 3))
check(clicked[:1] == [(3, 2)], "minimap: a click hits the cell in 4x4 cells (got %s)" % clicked[:1])
mini.center_camera((3, 2))
check(tuple(mini.center) == (12, 8), "minimap: center_camera works in view pixels: %s" % (tuple(mini.center),))
check(tuple(hero.pos) == (32, 16), "entity pixels stay the data's (16x16): %s" % (tuple(hero.pos),))

# ---------------------------------------------------------------------------
print("3. one swap restyles: view_texture = None inherits again; data swap reaches inheriting views")
mini.view_texture = None
mini.center_camera((3, 2))
s = Shot("mini_inherit")
check(s.rgb(NX + 4 * 1 + 2, NY + 2) == GREEN, "minimap without view_texture draws the data's texture")
check(tuple(mini.render_cell_size) == (4, 4), "view_cell_size still applies")
night = solid_sheet(16, 16, [BLACK, RED], "<night>")
data.texture = night
s = Shot("night")
check(s.rgb(MX + 16 * 1 + 8, MY + 8) == BLACK and s.rgb(NX + 4 * 1 + 2, NY + 2) == BLACK,
      "data.texture = night restyles both views")

# ---------------------------------------------------------------------------
print("4. warnings")
scene = mcrfpy.Scene("s454v_warn")
scene.activate()
d2 = mcrfpy.GridData(grid_size=(2, 2), texture=biome)
w = mcrfpy.GridView(grid=d2, pos=(0, 0), view_texture=contrast, parent=scene)
first = texture_warnings(lambda: Shot("warn1"))
again = texture_warnings(lambda: Shot("warn2"))
check(len(first) == 1 and "8x16" in first[0] and "16x16" in first[0],
      "case B: overriding warns once, naming both sizes: %s" % first)
check(not again, "and only once (%d)" % len(again))
w.view_texture = biome
check(not texture_warnings(lambda: Shot("warn3")), "view_texture is the data's texture: no warning")
f1 = mcrfpy.Texture("assets/kenney_tinydungeon.png", 16, 16)
f2 = mcrfpy.Texture("assets/kenney_tinydungeon.png", 16, 16)
d2.texture = f1
w.view_texture = f2
a = texture_warnings(lambda: Shot("warn4"))
check(len(a) == 1 and "share one texture" in a[0].lower(), "case A: the same file loaded twice: %s" % a)

bare = mcrfpy.GridData(grid_size=(2, 2))
bv = mcrfpy.GridView(grid=bare, pos=(0, 100), view_texture=biome, parent=scene)
check(not texture_warnings(lambda: Shot("warn5")), "a data with no texture, a view with one: no warning")
check(bare.texture is None, "and the default texture is not assigned to the data")
check(tuple(bv.render_cell_size) == (16, 16), "the view draws at its texture's size")

# ---------------------------------------------------------------------------
print("5. invariants: data cell size vs view cell size, camera invariant, caching parents")
scene = mcrfpy.Scene("s454v_more")
scene.activate()
warnings.simplefilter("ignore", mcrfpy.TextureWarning)
d3 = mcrfpy.GridData(grid_size=(4, 4), texture=biome)
fixed = mcrfpy.GridView(grid=d3, pos=(0, 0), view_cell_size=(8, 8), parent=scene)
follow = mcrfpy.GridView(grid=d3, pos=(100, 0), parent=scene)
fixed.center_camera((1, 1))
follow.center_camera((1, 1))
d3.cell_size = (32, 32)
check(tuple(fixed.center) == (8, 8) and tuple(fixed.size) == (32, 32),
      "a view with view_cell_size ignores the data's cell size change: %s %s" % (tuple(fixed.center), tuple(fixed.size)))
check(tuple(follow.center) == (32, 32) and tuple(follow.size) == (128, 128),
      "an inheriting view follows it: %s %s" % (tuple(follow.center), tuple(follow.size)))
fixed.center = (1e6, 0)            # legal at 8x8 cells; x8192 would put it past the limit (#558)
before = (fixed.view_cell_size, tuple(fixed.center), fixed.view_texture)
try:
    fixed.view_cell_size = (65536, 65536)
    check(False, "a view_cell_size that breaks the camera invariant raises")
except ValueError:
    check(True, "a view_cell_size that breaks the camera invariant raises ValueError")
check((fixed.view_cell_size, tuple(fixed.center), fixed.view_texture) == before, "and changes nothing")

holder = mcrfpy.Frame(pos=(200, 150), size=(64, 64), cache_subtree=True, parent=scene)
cached = mcrfpy.GridView(grid=d3, pos=(0, 0), size=(64, 64), view_cell_size=(16, 16), parent=holder)
d3.layer("tilesprite").fill(0)
s = Shot("cached1")
check(s.rgb(208, 158) == GREEN, "a GridView in a cache_subtree Frame draws the data's texture")
cached.view_texture = contrast
s = Shot("cached2")
check(s.rgb(208, 158) == WHITE, "assigning view_texture repaints the caching parent: %s" % (s.rgb(208, 158),))

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
