"""#791 review: a skinned glTF whose rest pose differs from its bind pose.

The bind pose (inverse bind matrices) is a straight chain up +Y; the rest pose (the nodes)
turns the root 180 degrees about Z, so the chain hangs down. With no clip and no pose the
model must draw what a pose starts from (the rest pose), posing one bone must not move the
others, and the entity's bounds must hold the rest pose (it is drawn, not culled).
"""
import math
import os
import sys
import tempfile

import mcrfpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _vp3d_pixels import make_viewport, shot, mask_bbox  # noqa: E402
from _skin_gltf import write_skinned_gltf, trs_matrix  # noqa: E402

fails = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        fails.append(msg)


def zrot(deg):
    h = math.radians(deg) / 2
    return (0.0, 0.0, math.sin(h), math.cos(h))


IDENT = (0.0, 0.0, 0.0, 1.0)
tmp = tempfile.mkdtemp(prefix="mcrf791b_")
BONES = [("b0", -1, (0, 0, 0), zrot(180), (1, 1, 1)),
         ("b1", 0, (0, 1, 0), IDENT, (1, 1, 1)),
         ("b2", 1, (0, 1, 0), IDENT, (1, 1, 1))]
BOXES = [((0, 0.5, 0), (0.15, 0.45, 0.15), 0),
         ((0, 1.5, 0), (0.15, 0.45, 0.15), 1),
         ((0, 2.5, 0), (0.15, 0.45, 0.15), 2)]
# bind: the straight chain at y = 0, 1, 2
IBM = [trs_matrix((0, -y, 0), IDENT, (1, 1, 1)) for y in (0, 1, 2)]
model = mcrfpy.Model3D(write_skinned_gltf(os.path.join(tmp, "bent.gltf"), BONES, BOXES, ibm=IBM))

_n = [0]


def draw(setup=None, cam=(0.0, -1.5, -7.0), target=(0.0, -1.5, 0.0)):
    _n[0] += 1
    vp = make_viewport("bvr%d" % _n[0], cam, target)
    vp.add_layer("empty")
    e = mcrfpy.Entity3D(model=model)
    vp.entities.append(e)
    e.world_x, e.world_y, e.world_z = 0.0, 0.0, 0.0
    if setup:
        setup(e)
    bb, pts = mask_bbox(shot())
    return bb, set(pts)


rest_bb, rest_pts = draw()
print("    rest bbox", rest_bb)
check(rest_bb is not None and rest_bb[3] > 70 and rest_bb[1] > 30, "no clip, no pose: the chain hangs down (rest), not up (bind)")
one_bb, one_pts = draw(lambda e: e.set_bone_pose("b2", rotation=IDENT))
check(one_pts == rest_pts, "posing b2 at its own rest value moves nothing (%s vs %s)" % (one_bb, rest_bb))
clr_bb, clr_pts = draw(lambda e: (e.set_bone_pose("b1", rotation=zrot(30)), e.clear_bone_pose()))
check(clr_pts == rest_pts, "a cleared pose draws the rest pose again")

# Culling: the camera sees only the hanging chain's lower end, far outside the bind bounds.
low_bb, _ = draw(cam=(0.0, -2.5, -1.0), target=(0.0, -2.5, 0.0))
check(low_bb is not None, "the rest pose's lower end is drawn, not culled by the bind bounds")

if fails:
    print("FAIL: %d check(s)" % len(fails))
    sys.exit(1)
print("PASS")
sys.exit(0)
