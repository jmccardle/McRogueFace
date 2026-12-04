"""#656: a skinned model with no clip playing draws its rest (bind) pose, not nothing.

Uses assets/models/RiggedSimple.glb (untracked asset pack; see EXTERNAL_INPUTS in run_tests.py).
"""
import os
import sys

import mcrfpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _vp3d_pixels import make_viewport, shot, mask_bbox, check  # noqa: E402

model = mcrfpy.Model3D("assets/models/RiggedSimple.glb")
check(model.has_skeleton, "RiggedSimple has a skeleton")


def draw(i, clip=None, as_entity=True):
    vp = make_viewport("rest%d" % i, (0, 1, 8), (0, 0, 0))
    vp.add_layer("empty")
    if as_entity:
        e = mcrfpy.Entity3D()
        vp.entities.append(e)
        e.model = model
        if clip:
            e.anim_clip = clip
    else:
        vp.add_mesh("m", model, (0, 0, 0))
    return mask_bbox(shot())


bb, pts = draw(0)
check(bb is not None and len(pts) > 500, "no clip: the rest pose is drawn (%s, %d px)" % (bb, len(pts)))
bb2, pts2 = draw(1, clip="animation_0")
check(bb2 is not None and len(pts2) > 500, "a clip playing draws (%s, %d px)" % (bb2, len(pts2)))
bb3, pts3 = draw(2, as_entity=False)
check(bb3 is not None and len(pts3) > 500, "add_mesh of a skinned model draws its rest pose too (%s, %d px)" % (bb3, len(pts3)))
print("PASS")
sys.exit(0)
