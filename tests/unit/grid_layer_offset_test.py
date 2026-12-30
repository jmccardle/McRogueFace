"""#701: GridLayer.offset -- a layer drawn displaced from the grid origin, in cells.

A layer's cell (x, y) draws at grid position (x + offset.x, y + offset.y). The offset is drawing
only: the layer's data accessors, GridPoint data and the grid's cell callbacks stay in their own
cells, and changing it repaints no chunk (the setter only recomposites).

Every scene is a Grid at the window's top-left with a black fill; a screenshot is read back with
tests/regression/_png.py. Chunks composite premultiplied (#562), so an opaque pixel reads back
exactly, and every texture is unsmoothed, so a cell at a whole-pixel position keeps its edges.
  1. ColorLayer, TileLayer, TerminalLayer (chunk cache): integer and fractional offsets, a layer
     partly and wholly outside the view, zoom 2.
  2. The uncached fallback path (#470: chunk textures too large to create) of each layer type.
  3. Camera rotation and zoom together: an integer offset is pixel-identical to moving the data.
  4. No chunk repaint on an offset change (get_metrics()["grid_chunks_repainted"]).
  5. animate("offset", ...) and its callback; validation (nan, inf, type).
  6. Data accessors and grid cells unchanged.
"""
import os
import sys
import tempfile
import warnings

import mcrfpy
from mcrfpy import automation

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "regression"))
from _png import read_png  # noqa: E402

TMPDIR = tempfile.mkdtemp(prefix="mcrf701_")
failures = []
RED, GREEN, BLUE, BLACK = (255, 0, 0), (0, 200, 0), (0, 0, 255), (0, 0, 0)
CROP = (240, 200)
_n = [0]


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def shot():
    _n[0] += 1
    path = os.path.join(TMPDIR, "s%d.png" % _n[0])
    mcrfpy.step(0)
    automation.screenshot(path)
    return read_png(path, *CROP)


def bbox(img, pred):
    """(x0, y0, x1, y1) of the pixels for which pred(rgb) holds, or None."""
    w, h, ch, px = img
    xs, ys = [], []
    for y in range(h):
        row = y * w
        for x in range(w):
            i = (row + x) * ch
            if pred(tuple(px[i:i + 3])):
                xs.append(x)
                ys.append(y)
    if not xs:
        return None
    return (min(xs), min(ys), max(xs) + 1, max(ys) + 1)


def is_(rgb):
    return lambda c: c == rgb


def scene_with(layers, grid_size=(10, 8), size=(160, 128), zoom=1.0, texture=None, rotation=0.0):
    """A Grid at (0, 0) whose camera puts grid pixel (0, 0) at the top-left of the view."""
    _n[0] += 1
    sc = mcrfpy.Scene("t701_%d" % _n[0])
    g = mcrfpy.Grid(grid_size=grid_size, pos=(0, 0), size=size,
                    texture=texture or mcrfpy.default_texture, layers=list(layers))
    g.fill_color = mcrfpy.Color(0, 0, 0, 255)
    g.zoom = zoom
    g.center = (size[0] / 2 / zoom, size[1] / 2 / zoom)
    g.camera_rotation = rotation
    sc.children.append(g)
    mcrfpy.current_scene = sc
    return g


def solid_texture(rgb, w=16, h=16, name="solid"):
    return mcrfpy.Texture.from_bytes(bytes(rgb + (255,)) * (w * h), w, h, w, h, name=name)


assert mcrfpy.default_texture.sprite_width == 16 and mcrfpy.default_texture.sprite_height == 16

# --- 1. ColorLayer through the chunk cache --------------------------------------------------
print("1. ColorLayer")
cl = mcrfpy.ColorLayer(z_index=-1, name="c")
grid = scene_with([cl])
cl.set((2, 2), mcrfpy.Color(*RED))
check(cl.offset == mcrfpy.Vector(0, 0) and isinstance(cl.offset, mcrfpy.Vector), "offset defaults to Vector(0, 0)")
check(bbox(shot(), is_(RED)) == (32, 32, 48, 48), "offset (0, 0): cell (2, 2) at pixels (32, 32)")
cl.offset = (1, 2)
check(cl.offset == mcrfpy.Vector(1, 2), "offset reads back what was set")
check(bbox(shot(), is_(RED)) == (48, 64, 64, 80), "integer offset (1, 2): drawn one cell right, two down")
cl.offset = mcrfpy.Vector(0.5, 0.25)
check(bbox(shot(), is_(RED)) == (40, 36, 56, 52), "fractional offset (0.5, 0.25): 8 px right, 4 px down")
cl.offset = (-2.5, 0)
check(bbox(shot(), is_(RED)) == (0, 32, 8, 48), "offset (-2.5, 0): the cell is half outside the view, on the left")
cl.offset = (-1, -1)
cl.set((0, 0), mcrfpy.Color(*RED))
cl.set((2, 2), mcrfpy.Color(0, 0, 0, 0))
check(bbox(shot(), is_(RED)) is None, "offset (-1, -1): cell (0, 0) is drawn wholly outside the view")
cl.set((0, 0), mcrfpy.Color(0, 0, 0, 0))
cl.set((9, 7), mcrfpy.Color(*RED))
cl.offset = (-0.5, -0.5)
check(bbox(shot(), is_(RED)) == (136, 104, 152, 120), "the last cell, offset (-0.5, -0.5)")
cl.offset = (20, 0)
check(bbox(shot(), is_(RED)) is None, "offset (20, 0): the whole layer is right of the view")
cl.offset = (-30, -30)
check(bbox(shot(), is_(RED)) is None, "offset (-30, -30): the whole layer is above and left of the view")
cl.offset = (3, 5)   # the layer's left part now covers cells the grid has beyond its size: none
cl.set((9, 7), mcrfpy.Color(0, 0, 0, 0))
cl.set((6, 2), mcrfpy.Color(*RED))   # grid position (9, 7): the last grid cell
check(bbox(shot(), is_(RED)) == (144, 112, 160, 128), "layer cell (6, 2) + offset (3, 5) at grid cell (9, 7)")

print("   the visible chunk range moves with the offset (chunks are 64 cells)")
wide = mcrfpy.ColorLayer(z_index=-1, name="w")
grid = scene_with([wide], grid_size=(200, 8))
wide.set((66, 2), mcrfpy.Color(*RED))
check(bbox(shot(), is_(RED)) is None, "cell (66, 2) is off to the right at offset (0, 0)")
wide.offset = (-64, 0)
check(bbox(shot(), is_(RED)) == (32, 32, 48, 48), "offset (-64, 0): the layer's second chunk is drawn")
wide.offset = (-63.5, 0)
check(bbox(shot(), is_(RED)) == (40, 32, 56, 48), "offset (-63.5, 0): fractional, across a chunk edge")
wide.set((63, 3), mcrfpy.Color(*RED))
check(bbox(shot(), is_(RED)) == (0, 32, 56, 64), "...and the first chunk's last column, half in view, too")

print("   zoom 2")
cl2 = mcrfpy.ColorLayer(z_index=-1, name="c")
grid = scene_with([cl2], zoom=2.0)
cl2.set((2, 2), mcrfpy.Color(*RED))
check(bbox(shot(), is_(RED)) == (64, 64, 96, 96), "zoom 2, offset (0, 0)")
cl2.offset = (0.5, 0.25)
check(bbox(shot(), is_(RED)) == (80, 72, 112, 104), "zoom 2, offset (0.5, 0.25): 16 px right, 8 px down")
cl2.offset = (-2.25, 1)
check(bbox(shot(), is_(RED)) == (0, 96, 24, 128), "zoom 2, offset (-2.25, 1): partly outside on the left")

# --- TileLayer --------------------------------------------------------------------------------
print("1b. TileLayer")
gtex = solid_texture(GREEN, name="green701")
tl = mcrfpy.TileLayer(z_index=-1, name="t", texture=gtex)
grid = scene_with([tl])
tl.set((4, 1), 0)
check(bbox(shot(), is_(GREEN)) == (64, 16, 80, 32), "offset (0, 0): tile (4, 1)")
tl.offset = (-1.5, 0.5)
check(bbox(shot(), is_(GREEN)) == (40, 24, 56, 40), "fractional offset (-1.5, 0.5)")
tl.offset = (2, 3)
check(bbox(shot(), is_(GREEN)) == (96, 64, 112, 80), "integer offset (2, 3)")
tl.offset = (0, -10)
check(bbox(shot(), is_(GREEN)) is None, "offset (0, -10): wholly above the view")
grid.zoom = 2.0
grid.center = (40, 32)
tl.offset = (-2.5, 0.5)
check(bbox(shot(), is_(GREEN)) == (48, 48, 80, 80), "zoom 2, offset (-2.5, 0.5)")

# --- TerminalLayer ----------------------------------------------------------------------------
print("1c. TerminalLayer")
FONT = mcrfpy.Font("assets/McRogueFaceMono-Regular.ttf")
TEX = mcrfpy.Texture.from_font(FONT, 16, codepoints=[(0x20, 0x7E)])
CW, CH = TEX.sprite_width, TEX.sprite_height
term_bg = mcrfpy.ColorLayer(z_index=-3, name="bg")
term = mcrfpy.TerminalLayer(texture=TEX, grid_size=(8, 4), z_index=-1)
grid = scene_with([term_bg, term], grid_size=(8, 4), size=(8 * CW, 4 * CH), texture=TEX)
term_bg.fill(mcrfpy.Color(*BLUE))
term.show_cursor = False
term.write(b"\x1b[48;2;200;0;0m \x1b[0m")   # cell (0, 0): a red background, no glyph
TRED = (200, 0, 0)
check(bbox(shot(), is_(TRED)) == (0, 0, CW, CH), "offset (0, 0): cell (0, 0)")
term.offset = (2, 1)
check(bbox(shot(), is_(TRED)) == (2 * CW, CH, 3 * CW, 2 * CH), "integer offset (2, 1), cached chunks")
term.offset = (0.5, 0.5)
want = (CW // 2, CH // 2, CW // 2 + CW, CH // 2 + CH)
if CW % 2 == 0 and CH % 2 == 0:
    check(bbox(shot(), is_(TRED)) == want, "fractional offset (0.5, 0.5)")
else:
    check(False, "atlas cell %dx%d is odd: pick a font size with even cells for this check" % (CW, CH))
term.offset = (-1, 0)
check(bbox(shot(), is_(TRED)) is None, "offset (-1, 0): cell (0, 0) is outside the view")
# The cursor is drawn over the chunks: it follows the offset too.
term.offset = (0, 0)
term.show_cursor = True
cursor = lambda c: c not in (BLUE, TRED, BLACK)  # noqa: E731 (outside the grid is black)
base = bbox(shot(), cursor)
term.offset = (3, 2)
moved = bbox(shot(), cursor)
check(base is not None and moved == (base[0] + 3 * CW, base[1] + 2 * CH, base[2] + 3 * CW, base[3] + 2 * CH),
      "the cursor follows the offset: %s -> %s" % (base, moved))
term.show_cursor = False

# --- 2. The uncached fallback path (#470) -----------------------------------------------------
# 64 cells of 1024 px: a 65536 px chunk texture, beyond any GL maximum, so each chunk is drawn
# cell by cell. zoom 1/64 makes a cell 16 px on screen.
print("2. fallback path (no chunk textures)")
with warnings.catch_warnings():
    warnings.simplefilter("ignore", mcrfpy.TextureWarning)
    fcl = mcrfpy.ColorLayer(z_index=-2, name="fc")
    ftl = mcrfpy.TileLayer(z_index=-1, name="ft", texture=gtex)
    grid = scene_with([fcl, ftl], grid_size=(64, 64), size=(160, 128))
    grid.cell_size = (1024, 1024)
    grid.zoom = 1 / 64
    grid.center = (80 * 64, 64 * 64)
    fcl.set((2, 2), mcrfpy.Color(*RED))
    ftl.set((5, 1), 0)
    img = shot()
    check(bbox(img, is_(RED)) == (32, 32, 48, 48) and bbox(img, is_(GREEN)) == (80, 16, 96, 32),
          "fallback, offset (0, 0)")
    fcl.offset = (0.5, 1)
    ftl.offset = (-1.25, 0.5)
    img = shot()
    check(bbox(img, is_(RED)) == (40, 48, 56, 64), "fallback ColorLayer, offset (0.5, 1)")
    check(bbox(img, is_(GREEN)) == (60, 24, 76, 40), "fallback TileLayer, offset (-1.25, 0.5)")

    fbg = mcrfpy.ColorLayer(z_index=-3, name="bg")
    fterm = mcrfpy.TerminalLayer(texture=TEX, grid_size=(64, 64), z_index=-1)
    grid = scene_with([fbg, fterm], grid_size=(64, 64), size=(160, 128), texture=TEX)
    grid.cell_size = (1024, 1024)
    grid.zoom = 1 / 64
    grid.center = (80 * 64, 64 * 64)
    fbg.fill(mcrfpy.Color(*BLUE))
    fterm.show_cursor = False
    fterm.write(b"\x1b[48;2;200;0;0m \x1b[0m")
    check(bbox(shot(), is_(TRED)) == (0, 0, 16, 16), "fallback TerminalLayer, offset (0, 0)")
    fterm.offset = (2.5, 1)
    check(bbox(shot(), is_(TRED)) == (40, 16, 56, 32), "fallback TerminalLayer, offset (2.5, 1)")

# --- 3. Rotation and zoom: an integer offset is the same picture as moved data -----------------
print("3. camera rotation and zoom")


def rotated(offset, cell):
    layer = mcrfpy.ColorLayer(z_index=-1, name="c")
    scene_with([layer], zoom=1.5, rotation=30.0)
    layer.set(cell, mcrfpy.Color(*RED))
    layer.offset = offset
    return shot()


a = rotated((1, 2), (2, 2))
b = rotated((0, 0), (3, 4))
check(a[3] == b[3] and bbox(a, lambda c: c[0] > 100 and c[1] < 60) is not None,
      "rotation 30, zoom 1.5: offset (1, 2) is pixel-identical to the cell moved by (1, 2)")
c = rotated((0, 0), (2, 2))
check(c[3] != a[3], "...and differs from no offset")

# --- 4. No chunk repaint on an offset change ---------------------------------------------------
print("4. no chunk repaint")
rl = mcrfpy.ColorLayer(z_index=-1, name="c")
grid = scene_with([rl])
rl.fill(mcrfpy.Color(10, 20, 30, 255))
shot()
shot()
check(mcrfpy.get_metrics()["grid_chunks_repainted"] == 0, "nothing dirty: nothing repainted")
rl.offset = (1.5, -0.5)
img = shot()
check(mcrfpy.get_metrics()["grid_chunks_repainted"] == 0, "an offset change repaints no chunk")
check(bbox(img, is_((10, 20, 30))) == (24, 0, 160, 120), "...and the layer is drawn at the new offset")
rl.set((0, 0), mcrfpy.Color(*RED))
shot()
check(mcrfpy.get_metrics()["grid_chunks_repainted"] >= 1, "a data change still repaints (the counter is live)")
# A cached parent (cache_subtree) recomposites when the offset changes.
frame = mcrfpy.Frame(pos=(0, 0), size=(160, 128), cache_subtree=True)
sc = mcrfpy.Scene("t701_cached")
g2 = mcrfpy.Grid(grid_size=(10, 8), pos=(0, 0), size=(160, 128), texture=mcrfpy.default_texture)
g2.fill_color = mcrfpy.Color(0, 0, 0, 255)
cached_layer = mcrfpy.ColorLayer(z_index=-1, name="c")
g2.add_layer(cached_layer)
cached_layer.set((1, 1), mcrfpy.Color(*RED))
frame.children.append(g2)
sc.children.append(frame)
mcrfpy.current_scene = sc
check(bbox(shot(), is_(RED)) == (16, 16, 32, 32), "inside a cache_subtree Frame, offset (0, 0)")
cached_layer.offset = (2, 0)
check(bbox(shot(), is_(RED)) == (48, 16, 64, 32), "inside a cache_subtree Frame, the offset repaints the cache")

# --- 5. animate ---------------------------------------------------------------------------------
print("5. animate")
al = mcrfpy.ColorLayer(z_index=-1, name="c")
grid = scene_with([al])
done = []
anim = al.animate("offset", (4, 2), 1.0, callback=lambda t, p, v: done.append((t, p, v)))
check(anim is not None and anim.property == "offset", "animate() returns the animation")
mcrfpy.step(0.5)
check(abs(al.offset.x - 2) < 1e-4 and abs(al.offset.y - 1) < 1e-4, "half way: %s" % (al.offset,))
mcrfpy.step(0.6)
check(al.offset == mcrfpy.Vector(4, 2), "the end value: %s" % (al.offset,))
check(len(done) == 1 and done[0][0] is al and done[0][1] == "offset", "the callback gets (layer, 'offset', value)")
al.animate("offset", (-1, 0), 1.0, delta=True)
mcrfpy.step(1.0)
check(al.offset == mcrfpy.Vector(3, 2), "delta=True adds to the current offset")
chain = mcrfpy.AnimationChain((al, "offset", (0, 0), 0.5), (al, "offset", (2, 0), 0.5)).start()
mcrfpy.step(0.5)
check(al.offset == mcrfpy.Vector(0, 0), "an AnimationChain step on a layer: %s" % (al.offset,))
mcrfpy.step(0.5)
check(al.offset == mcrfpy.Vector(2, 0), "...and its next step: %s" % (al.offset,))
al.offset = (3, 2)
tl2 = mcrfpy.TileLayer(z_index=-1, name="t", texture=gtex)
tl2.animate("offset", (0, 3), 0.5)
mcrfpy.step(0.5)
check(tl2.offset == mcrfpy.Vector(0, 3), "a TileLayer animates (off any grid)")
term.animate("offset", (1, 1), 0.5)
mcrfpy.step(0.5)
check(term.offset == mcrfpy.Vector(1, 1), "a TerminalLayer animates")
try:
    al.animate("z_index", 3, 1.0)
    check(False, "animate('z_index') raises")
except ValueError as e:
    check("ColorLayer" in str(e), "an attribute that is not animatable raises ValueError: %s" % e)
try:
    term.animate("nope", 3, 1.0)
    check(False, "animate('nope') raises")
except ValueError as e:
    check("TerminalLayer" in str(e), "the error names the TerminalLayer: %s" % e)

# --- validation -------------------------------------------------------------------------------
print("5b. validation")
for bad, exc in (((float("nan"), 0), ValueError), ((0, float("inf")), ValueError),
                 ((1e39, 0), OverflowError), ("ab", TypeError), (3, TypeError), ((1, 2, 3), TypeError)):
    try:
        al.offset = bad
        check(False, "offset = %r raises %s" % (bad, exc.__name__))
    except exc:
        check(al.offset == mcrfpy.Vector(3, 2), "offset = %r raises %s and changes nothing" % (bad, exc.__name__))
try:
    del al.offset
    check(False, "del offset raises")
except (TypeError, AttributeError):
    check(True, "del offset raises")
try:
    al.animate("offset", (float("nan"), 0), 1.0)
    check(False, "animate to nan raises")
except ValueError:
    check(True, "animate('offset', (nan, 0)) raises ValueError")
al.offset = (3e38, 0)
try:
    al.animate("offset", (3e38, 0), 1.0, delta=True)
    check(False, "a delta past float range raises")
except (ValueError, OverflowError) as e:
    check(True, "a delta end past float range raises %s" % type(e).__name__)

# --- 6. Data accessors and grid cells are unchanged ----------------------------------------------
print("6. data and cells")
dl = mcrfpy.ColorLayer(z_index=-1, name="d")
grid = scene_with([dl])
dl.set((2, 3), mcrfpy.Color(*RED))
dl.offset = (3, 1)
check(dl.at(2, 3) == mcrfpy.Color(*RED) and dl.at(5, 4) != mcrfpy.Color(*RED),
      "at() reads the layer's own cells")
check(dl[2, 3] == mcrfpy.Color(*RED), "subscript reads the layer's own cells")
check(grid.at(2, 3).d == mcrfpy.Color(*RED), "GridPoint layer access is in the layer's cells")
check(tuple(dl.grid_size) == (10, 8), "grid_size unchanged")

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
