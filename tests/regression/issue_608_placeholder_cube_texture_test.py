"""Regression test for #608 - an untextured Entity3D (it was the placeholder cube; since #655
a model-less Entity3D draws nothing, so the cube here is Model3D.cube()) drew textured with a
billboard's atlas instead of its own solid colour.

An untextured Entity3D must draw one flat lit colour per face, in its own `color`, whether
or not a textured billboard exists in the viewport, whichever was added first, and on every
frame (state left over from the previous frame's billboard pass must not reach it).

The billboard's atlas is a red/blue per-texel checker, so any texture sampling on the cube
shows up as red/blue-dominant or dark pixels. The cube is green. Pixels are classified by
channel dominance, not exact RGB, so lighting does not matter.

Ground truth is the screenshot, decoded here.
"""
import os
import sys
import tempfile

import mcrfpy
from mcrfpy import automation

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # --exec does not
from _png import read_png  # noqa: E402

TMPDIR = tempfile.mkdtemp(prefix="mcrf608_")
failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


W, H = 1024, 768
BG = (128, 128, 128)
CUBE_COLOR = mcrfpy.Color(40, 200, 40)
# The cube sits at the screen centre; the billboard is well to the right of it.
CUBE_BOX = (330, 190, 694, 560)


def make_checker_atlas():
    px = bytearray()
    for y in range(32):
        for x in range(32):
            px += bytes((255, 0, 0, 255)) if (x + y) % 2 == 0 else bytes((0, 0, 255, 255))
    return mcrfpy.Texture.from_bytes(bytes(px), 32, 32, 16, 16)


def classify(r, g, b):
    if max(r, g, b) - min(r, g, b) < 25 and max(r, g, b) >= 60:
        return "neutral"          # background / grey floor
    if g >= 1.5 * max(r, b) and g > 30:
        return "green"
    return "wrong"                # red, blue, black/dark, or texture-modulated


def inspect(path):
    w, h, ch, px = read_png(path, W, CUBE_BOX[3])
    x0, y0, x1, y1 = CUBE_BOX
    green = {}
    wrong = 0
    for y in range(y0, y1):
        for x in range(x0, x1):
            i = (y * w + x) * ch
            rgb = (px[i], px[i + 1], px[i + 2])
            k = classify(*rgb)
            if k == "green":
                green[rgb] = green.get(rgb, 0) + 1
            elif k == "wrong":
                wrong += 1
    return green, wrong


def build(name, order):
    """order: "none" (no billboard), "entity_first", "billboard_first"."""
    scene = mcrfpy.Scene(name)
    vp = mcrfpy.Viewport3D(pos=(0, 0), size=(W, H), render_resolution=(W // 2, H // 2), fov=60.0,
                           camera_pos=(0, 3, 6), camera_target=(0, 0.5, 0), bg_color=BG)
    vp.enable_vertex_snap = False
    vp.enable_dither = False
    vp.enable_fog = False
    scene.children.append(vp)

    floor = mcrfpy.VoxelGrid((12, 1, 12), cell_size=1.0)
    stone = floor.add_material("stone", mcrfpy.Color(110, 110, 110))
    floor.fill_box((0, 0, 0), (11, 0, 11), stone)
    floor.offset = (-6.0, -1.0, -6.0)
    vp.add_voxel_layer(floor)

    def add_entity():
        e = mcrfpy.Entity3D(pos=(0, 0), scale=(1.5, 1.5, 1.5), color=CUBE_COLOR)
        e.model = mcrfpy.Model3D.cube(1.0)
        vp.entities.append(e)
        e.world_x, e.world_y, e.world_z = 0.0, 0.75, 0.0

    def add_billboard():
        vp.add_billboard(mcrfpy.Billboard(texture=make_checker_atlas(), sprite_index=1,
                                          pos=(4.0, 1.0, 0.0), scale=2.0))

    if order == "billboard_first":
        add_billboard()
        add_entity()
    else:
        add_entity()
        if order == "entity_first":
            add_billboard()
    return scene


for order in ("none", "entity_first", "billboard_first"):
    print("scene: %s" % order)
    mcrfpy.current_scene = build("issue608_" + order, order)
    # Two frames: the second sees whatever the first frame's billboard pass left behind.
    for frame in (0, 1):
        path = os.path.join(TMPDIR, "%s_%d.png" % (order, frame))
        automation.screenshot(path)
        green, wrong = inspect(path)
        n_green = sum(green.values())
        label = "%s frame %d" % (order, frame)
        check(n_green > 5000, "%s: cube drawn in its green colour (%d px)" % (label, n_green))
        check(wrong == 0, "%s: no textured / off-colour pixels on the cube (%d px)" % (label, wrong))
        # Flat shading: a few face colours (+ a handful of edge blends), not a texture.
        major = [c for c, k in green.items() if k > 200]
        check(1 <= len(major) <= 3,
              "%s: 1-3 flat face colours (%d: %s)" % (label, len(major), sorted(major)))
        check(sum(green[c] for c in major) >= 0.97 * n_green,
              "%s: faces are flat (%d of %d px in face colours)"
              % (label, sum(green[c] for c in major), n_green))

# #655: with the same billboard in the viewport, a model-less entity draws no pixels of its
# own (the billboard stays clear of the box).
print("scene: modelless")
scene = build("issue608_modelless", "billboard_first")
vp = scene.children[0]
vp.entities[0].model = None
mcrfpy.current_scene = scene
path = os.path.join(TMPDIR, "modelless.png")
automation.screenshot(path)
green, wrong = inspect(path)
check(sum(green.values()) == 0, "model-less entity: no green cube drawn (%d px)" % sum(green.values()))

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
