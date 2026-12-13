"""Regression test for #655: an Entity3D with no model drew an orange placeholder cube.

Rule: no model = nothing drawn. Model3D.cube() is the way to ask for a cube. A model-less
Entity3D is an invisible group node: its children still draw (a vehicle root whose children
are body and wheels), placed relative to it.
"""
import os
import sys

import mcrfpy

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "unit"))
from _vp3d_pixels import make_viewport, shot, px, check, W, H  # noqa: E402

BG = (40, 60, 90)
FLAT = dict(light_color=(0, 0, 0), ambient_color=(255, 255, 255))


def off_bg(img):
    return [(x, y) for y in range(H) for x in range(W) if px(img, x, y) != BG]


vp = make_viewport("e655", (0.0, 0.0, 8.0), (0.0, 0.0, 0.0), **FLAT)
vp.bg_color = BG

# 1. A model-less entity alone draws nothing (model is None; default color is white).
root = mcrfpy.Entity3D()
vp.entities.append(root)
root.world_x, root.world_y, root.world_z = 0.0, 0.0, 0.0
check(root.model is None, "a new Entity3D has no model")
bad = off_bg(shot())
check(not bad, f"model-less entity draws no pixels ({len(bad)} differ, first {bad[:3]})")

# 2. Its child with a model draws, offset from the parent; the parent still draws nothing.
kid = mcrfpy.Entity3D(color=(255, 0, 0))
kid.model = mcrfpy.Model3D.cube(1.0)
root.children.append(kid)
kid.world_x, kid.world_y, kid.world_z = 2.0, 0.0, 0.0   # local offset from the root
img = shot()
bad = off_bg(img)
check(bad, "the child of a model-less entity draws")
check(all(x > W // 2 + 5 for x, _ in bad),
      "only the child (right of centre) draws; nothing at the parent's origin")
check(px(img, W // 2, H // 2) == BG, "the parent's origin is background")

# 3. A model-less root moved off-centre carries its child along (the group node places it).
root.world_x = -4.0
img = shot()
bad = off_bg(img)
check(bad and all(x < W // 2 for x, _ in bad), "moving the model-less root moves the child")

# 4. Model3D.cube() gives a model-less entity a cube when wanted.
cube = mcrfpy.Entity3D(color=(0, 255, 0))
cube.model = mcrfpy.Model3D.cube(1.0)
vp.entities.append(cube)
check(len(off_bg(shot())) > 0, "an entity with Model3D.cube() draws")

print("PASS")
sys.exit(0)
