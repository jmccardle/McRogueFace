"""Regression test for #582 - Billboard.sprite_index was a no-op.

Billboard::render computed the sprite cell's UV offset/scale and handed it to uniforms
(u_uv_offset / u_uv_scale) that no 3D shader declared, so every billboard drew the whole
atlas. A billboard must draw exactly its cell, with nothing from the neighbouring cells at
its edges, in every facing mode; changing sprite_index at runtime must change the frame;
and transparent texels of the cell must stay transparent (the fragment shader discards
alpha < 0.5).

Atlas: 48x16, three 16x16 cells. 0 = solid red, 1 = solid blue, 2 = transparent with a
green 8x8 centre. Four billboards in a row, one band of the screenshot each:
  A  facing="camera"    index 0 -> 1
  B  facing="camera_y"  index 1 -> 0
  C  facing="fixed"     index 0 -> 1
  D  facing="camera"    index 2 (alpha)
Then a 2x2 atlas (32x32: row 0 = red, blue; row 1 = green, transparent), which takes the
cell's row from index // columns and must not flip it (texture rows are stored top-down,
GL's V runs bottom-up): index 0 red, 1 blue, 2 green, 3 draws nothing.
Pixels are classified by channel dominance, not exact RGB, so lighting/quantisation does
not matter; the checks are strict about colours from the wrong cell.

Ground truth is the screenshot, decoded here.
"""
import math
import os
import sys
import tempfile

import mcrfpy
from mcrfpy import automation

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # --exec does not
from _png import read_png  # noqa: E402

TMPDIR = tempfile.mkdtemp(prefix="mcrf582_")
failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


W, H = 1024, 768
FOV = 60.0
CAM_Z = 10.0
BB_SCALE = 2.0
XS = (-4.5, -1.5, 1.5, 4.5)
BG = (128, 128, 128)


def make_atlas():
    px = bytearray()
    for y in range(16):
        for x in range(48):
            cell, cx = divmod(x, 16)
            if cell == 0:
                px += bytes((255, 0, 0, 255))
            elif cell == 1:
                px += bytes((0, 0, 255, 255))
            elif 4 <= cx < 12 and 4 <= y < 12:
                px += bytes((0, 255, 0, 255))
            else:
                px += bytes((0, 0, 0, 0))
    return mcrfpy.Texture.from_bytes(bytes(px), 48, 16, 16, 16)


def classify(r, g, b):
    if r >= 2 * max(g, b) + 20:
        return "red"
    if b >= 2 * max(r, g) + 20:
        return "blue"
    if g >= 2 * max(r, b) + 20:
        return "green"
    if max(r, g, b) < 40:
        return "black"
    return "other"


def bands():
    """Screen-space box around each billboard (it is 2 units square at distance 10)."""
    half_h = math.tan(math.radians(FOV / 2)) * CAM_Z   # world units, half screen height
    half_w = half_h * W / H
    out = []
    side = BB_SCALE / 2 / half_h * (H / 2)              # half billboard size in pixels
    for x in XS:
        cx = W / 2 + x / half_w * (W / 2)
        out.append((int(cx - side - 6), int(H / 2 - side - 6),
                    int(cx + side + 6), int(H / 2 + side + 6)))
    return out


def census(img, box):
    w, h, ch, px = img
    x0, y0, x1, y1 = box
    counts = {"red": 0, "blue": 0, "green": 0, "black": 0, "other": 0}
    for y in range(max(0, y0), min(h, y1)):
        row = y * w
        for x in range(max(0, x0), min(w, x1)):
            i = (row + x) * ch
            counts[classify(px[i], px[i + 1], px[i + 2])] += 1
    return counts


_n = [0]


def shot():
    _n[0] += 1
    path = os.path.join(TMPDIR, "f%d.png" % _n[0])
    automation.screenshot(path)
    boxes = bands()
    crop_h = max(b[3] for b in boxes) + 1
    img = read_png(path, W, crop_h)
    return [census(img, b) for b in boxes]


def expect_solid(label, c, colour):
    other = "blue" if colour == "red" else "red"
    check(c[colour] > 2000, "%s: drawn in %s (%d px)" % (label, colour, c[colour]))
    check(c[other] == 0, "%s: no %s from the neighbouring cell (%d px)" % (label, other, c[other]))
    check(c["green"] == 0 and c["black"] == 0,
          "%s: nothing from cell 2 (green %d, black %d)" % (label, c["green"], c["black"]))


def expect_alpha_cell(label, c):
    check(c["green"] > 300, "%s: green centre of cell 2 drawn (%d px)" % (label, c["green"]))
    check(c["red"] == 0 and c["blue"] == 0,
          "%s: no red/blue from cells 0/1 (red %d, blue %d)" % (label, c["red"], c["blue"]))
    check(c["black"] == 0,
          "%s: transparent texels not drawn opaque (%d black px)" % (label, c["black"]))


scene = mcrfpy.Scene("issue582")
mcrfpy.current_scene = scene
vp = mcrfpy.Viewport3D(pos=(0, 0), size=(W, H), render_resolution=(W // 2, H // 2), fov=FOV,
                       camera_pos=(0, 1, CAM_Z), camera_target=(0, 1, 0), bg_color=BG)
vp.enable_vertex_snap = False
vp.enable_dither = False
vp.enable_fog = False
scene.children.append(vp)

floor = mcrfpy.VoxelGrid((14, 1, 4), cell_size=1.0)
stone = floor.add_material("stone", mcrfpy.Color(110, 110, 110))
floor.fill_box((0, 0, 0), (13, 0, 3), stone)
floor.offset = (-7.0, -1.0, -2.0)
vp.add_voxel_layer(floor)

atlas = make_atlas()
A = mcrfpy.Billboard(texture=atlas, sprite_index=0, pos=(XS[0], 1, 0), scale=BB_SCALE, facing="camera")
B = mcrfpy.Billboard(texture=atlas, sprite_index=1, pos=(XS[1], 1, 0), scale=BB_SCALE, facing="camera_y")
C = mcrfpy.Billboard(texture=atlas, sprite_index=0, pos=(XS[2], 1, 0), scale=BB_SCALE, facing="fixed")
D = mcrfpy.Billboard(texture=atlas, sprite_index=2, pos=(XS[3], 1, 0), scale=BB_SCALE, facing="camera")
for bb in (A, B, C, D):
    vp.add_billboard(bb)

print("frame 0")
a, b, c, d = shot()
expect_solid("A camera idx0", a, "red")
expect_solid("B camera_y idx1", b, "blue")
expect_solid("C fixed idx0", c, "red")
expect_alpha_cell("D camera idx2", d)

print("frame 1: indices swapped at runtime")
A.sprite_index, B.sprite_index, C.sprite_index = 1, 0, 1
a, b, c, d = shot()
expect_solid("A camera idx1", a, "blue")
expect_solid("B camera_y idx0", b, "red")
expect_solid("C fixed idx1", c, "blue")
expect_alpha_cell("D camera idx2", d)

print("frame 2: a 2x2 atlas (multi-row)")


def make_grid_atlas():
    px = bytearray()
    for y in range(32):
        for x in range(32):
            cell = (y // 16) * 2 + x // 16
            px += bytes(((255, 0, 0, 255), (0, 0, 255, 255), (0, 255, 0, 255), (0, 0, 0, 0))[cell])
    return mcrfpy.Texture.from_bytes(bytes(px), 32, 32, 16, 16)


grid = make_grid_atlas()
check(grid.sprite_count == 4, "2x2 atlas has 4 sprites (%d)" % grid.sprite_count)
for bb, idx in ((A, 0), (B, 1), (C, 2), (D, 3)):
    bb.sprite_index = 0
    bb.texture = grid
    bb.sprite_index = idx
a, b, c, d = shot()
expect_solid("A camera 2x2 idx0 (row 0, col 0)", a, "red")
expect_solid("B camera_y 2x2 idx1 (row 0, col 1)", b, "blue")
check(c["green"] > 2000, "C fixed 2x2 idx2 (row 1, col 0): drawn in green (%d px)" % c["green"])
check(c["red"] == 0 and c["blue"] == 0 and c["black"] == 0,
      "C: nothing from row 0 or the transparent cell (red %d, blue %d, black %d)"
      % (c["red"], c["blue"], c["black"]))
check(d["red"] == 0 and d["blue"] == 0 and d["green"] == 0 and d["black"] == 0,
      "D camera 2x2 idx3: the transparent cell draws nothing (%r)" % d)

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
