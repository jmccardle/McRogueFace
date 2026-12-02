"""#628: Entity3D frustum culling used a radius of scale.x * 2, ignoring scale.y / scale.z and
the model's own size, so long or tall objects vanished at the screen edge while still partly
on screen.

Each case puts an object's CENTRE outside the view with part of it inside, and requires
pixels at that edge: a bar scaled (0.1, 1, 10) and turned so its long axis runs across the
screen, a 6-unit model at scale 1, and a tall placeholder cube scaled in y only. (That an
entity wholly outside is still culled is checked on the bounds helper itself, in
tests/unit/math3d_test.cpp.)
"""
import os
import sys

import mcrfpy

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "unit"))
from _vp3d_pixels import make_viewport, shot, W, H, px, check  # noqa: E402

FLAT = dict(light_color=(0, 0, 0), ambient_color=(255, 255, 255))
CAM = (0.0, 6.0, 10.0)
n = [0]


def scene_with(model, pos, rotation=0.0, scale=1.0):
    n[0] += 1
    vp = make_viewport("i628_%d" % n[0], CAM, (0.0, 0.0, 0.0), **FLAT)
    vp.add_layer("empty")
    e = mcrfpy.Entity3D(rotation=rotation, scale=scale)
    vp.entities.append(e)
    if model is not None:
        e.model = model
    e.world_x, e.world_y, e.world_z = pos
    return shot()


def lit_columns(img):
    return sorted({x for y in range(H) for x in range(W) if max(px(img, x, y)) > 40})


# A bar 10 long (scale z), turned 90 so it runs along world x, centre past the right edge.
img = scene_with(mcrfpy.Model3D.cube(1.0), (11.0, 0.5, 0.0), rotation=90.0, scale=(0.1, 1.0, 10.0))
cols = lit_columns(img)
check(cols and cols[-1] == W - 1, "long bar (scale z=10) reaches the right edge: columns %s" % (cols[:1] + cols[-1:],))

# A 6-unit model at scale 1 (radius was always 2), centre past the left edge.
img = scene_with(mcrfpy.Model3D.cube(6.0), (-13.5, 0.0, -3.0))
cols = lit_columns(img)
check(cols and cols[0] == 0, "6-unit model reaches the left edge: columns %s" % (cols[:1] + cols[-1:],))

# Placeholder cube (no model) scaled in y only: centre above the top edge, bottom in view.
img = scene_with(None, (0.0, 14.0, -4.0), scale=(0.5, 20.0, 0.5))
rows = sorted({y for y in range(H) for x in range(W) if max(px(img, x, y)) > 40})
check(rows and rows[0] == 0, "tall placeholder cube (scale y=20) reaches the top edge: rows %s" % (rows[:1] + rows[-1:],))

print("PASS")
sys.exit(0)
