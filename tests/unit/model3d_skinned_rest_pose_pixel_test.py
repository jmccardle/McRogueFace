"""#656: a skinned model with no clip playing draws its rest pose, not nothing.

Uses assets/models/sprout.glb, the engine's tracked skinned sample (#717; clips idle, walk).
"No clip playing" covers every form: never set, set to "", and set to a name with no
clip. All three draw the same pose: the bind pose, which is the rest pose for a model
with no clip playing (D1 resolved: #614 wins over the review's rest-pose wording).
"""
import os
import sys

import mcrfpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _vp3d_pixels import make_viewport, shot, mask_bbox, check  # noqa: E402

model = mcrfpy.Model3D("../assets/models/sprout.glb")
check(model.has_skeleton, "sprout has a skeleton")


_UNSET = object()


def draw(i, clip=_UNSET, as_entity=True):
    vp = make_viewport("rest%d" % i, (0.5, 0.9, -3.0), (0.5, 0.9, 0.5))
    vp.add_layer("empty")
    if as_entity:
        e = mcrfpy.Entity3D()
        vp.entities.append(e)
        e.model = model
        e.world_y = 0.0
        if clip is not _UNSET:
            # Set a real clip first: the regression is clearing back to "" (or to
            # a missing name) after a clip played, which used to leave the bind pose.
            e.anim_clip = "walk"
            e.anim_clip = clip
    else:
        vp.add_mesh("m", model, (0, 0, 0))
    return mask_bbox(shot())


bb, pts = draw(0)
check(bb is not None and len(pts) > 150, "no clip: the rest pose is drawn (%s, %d px)" % (bb, len(pts)))
bb2, pts2 = draw(1, clip="walk")
check(bb2 is not None and len(pts2) > 150, "a clip playing draws (%s, %d px)" % (bb2, len(pts2)))
bb3, pts3 = draw(2, as_entity=False)
check(bb3 is not None and len(pts3) > 150, "add_mesh of a skinned model draws its rest pose too (%s, %d px)" % (bb3, len(pts3)))
for i, clip in ((3, ""), (4, "no-such-clip")):
    bbn, ptsn = draw(i, clip=clip)
    check(bbn == bb and len(ptsn) == len(pts),
          "anim_clip=%r draws the same rest pose (%s, %d px)" % (clip, bbn, len(ptsn)))
print("PASS")
sys.exit(0)
