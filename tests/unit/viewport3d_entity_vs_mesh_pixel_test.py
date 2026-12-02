"""An Entity3D and a mesh instance (Viewport3D.add_mesh) with the same model and transform
draw the same pixels.

Both build their model matrix from position, yaw (rotation), pitch, roll and a (sx, sy, sz)
scale (#609), and both go through the same normal matrix (#586), so the silhouettes and the
lit shading must match pixel for pixel. Cases: identity; yaw with a non-uniform scale; all
three angles with a non-uniform scale, flat-lit (silhouette) and lit by a directional light
(shading).

Needs 3D capture in automation.screenshot() (#585 / #606).
"""
import sys
import os

import mcrfpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _vp3d_pixels import make_viewport, shot, mask_bbox, W, H, px, check  # noqa: E402

FLAT = dict(light_color=(0, 0, 0), ambient_color=(255, 255, 255))
LIT = dict(light_dir=(0.4, -1.0, -0.3), light_color=(200, 200, 200), ambient_color=(40, 40, 40))
cube = mcrfpy.Model3D.cube(1.0)
P = (3.0, 1.0, 2.0)
CAM = (7.0, 5.0, 8.0)
n = [0]


def render(kind, rot, pitch, roll, sc, light):
    n[0] += 1
    vp = make_viewport("evm%d" % n[0], CAM, P, **light)
    if kind == "mesh":
        vp.add_mesh("a", cube, P, rotation=rot, pitch=pitch, roll=roll, scale=sc)
    else:
        vp.add_layer("empty")
        e = mcrfpy.Entity3D(pos=(0, 0), rotation=rot, pitch=pitch, roll=roll, scale=sc)
        vp.entities.append(e)
        e.model = cube
        e.world_x, e.world_y, e.world_z = P
    return shot()


CASES = (
    (0, 0, 0, (1, 1, 1)),
    (30, 0, 0, (2, 1, 1)),
    (40, 25, 15, (3, 1, 0.5)),
)
for light_name, light in (("flat", FLAT), ("lit", LIT)):
    for rot, pitch, roll, sc in CASES:
        label = "%s rot=%s pitch=%s roll=%s scale=%s" % (light_name, rot, pitch, roll, sc)
        a = render("mesh", rot, pitch, roll, sc, light)
        b = render("entity", rot, pitch, roll, sc, light)
        bb_a, pts = mask_bbox(a, 1)
        bb_b, _ = mask_bbox(b, 1)
        check(bb_a is not None and len(pts) > 200, "%s: the mesh covers pixels (%d)" % (label, len(pts)))
        check(bb_a == bb_b, "%s: same silhouette box: mesh %s entity %s" % (label, bb_a, bb_b))
        diff = [(x, y) for y in range(H) for x in range(W)
                if max(abs(p - q) for p, q in zip(px(a, x, y), px(b, x, y))) > 2]
        check(not diff, "%s: identical pixels (%d differ, e.g. %s)" % (label, len(diff), diff[:3]))

print("PASS")
sys.exit(0)
