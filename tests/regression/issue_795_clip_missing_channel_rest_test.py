"""#795: a clip that animates only some of a bone's channels keeps the bone's rest values
for the others.

One bone with a rest translation, a 90-degree rest rotation about Z and a non-uniform rest
scale skins a tall box. Three clips each animate ONE channel, keyed at the bone's own rest
value: so every clip must draw exactly the rest pose (no clip playing). Before the fix a
missing rotation became identity and a missing scale (1, 1, 1): the translation-only clip
drew the box turned and squashed, the rotation-only clip squashed, the scale-only clip turned.
"""
import math
import os
import sys
import tempfile

import mcrfpy

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "unit"))
from _vp3d_pixels import make_viewport, shot, mask_bbox, check  # noqa: E402
from _skin_gltf import write_skinned_gltf  # noqa: E402

REST_T = (0.0, 0.25, 0.0)
H = math.sqrt(0.5)
REST_R = (0.0, 0.0, H, H)          # 90 degrees about +Z
REST_S = (1.5, 1.0, 1.0)

tmp = tempfile.mkdtemp(prefix="mcrf795_")


def build(matrix_nodes):
    path = os.path.join(tmp, "bone%d.gltf" % matrix_nodes)
    return write_skinned_gltf(
        path, matrix_nodes=matrix_nodes,
        bones=[("b", -1, REST_T, REST_R, REST_S)],
        boxes=[((0.0, 0.0, 0.0), (0.2, 1.0, 0.2), 0)],
        clips={
            "move": [(0, "translation", [0.0, 1.0], [REST_T, REST_T])],
            "turn": [(0, "rotation", [0.0, 1.0], [REST_R, REST_R])],
            "grow": [(0, "scale", [0.0, 1.0], [REST_S, REST_S])],
        })


def draw(model, i, clip):
    vp = make_viewport("c795_%d_%s" % (i, model.name), (0.0, 0.0, -4.0), (0.0, 0.0, 0.0))
    vp.add_layer("empty")
    e = mcrfpy.Entity3D(model=model)
    vp.entities.append(e)
    e.world_x, e.world_y, e.world_z = 0.0, 0.0, 0.0
    if clip:
        e.anim_clip = clip
        e.anim_paused = True
        e.anim_time = 0.5
    return mask_bbox(shot())


# The rest pose given as T / R / S, and as a node matrix (decomposed at load)
for matrix_nodes in (False, True):
    model = mcrfpy.Model3D(build(matrix_nodes))
    print("rest pose as %s:" % ("a matrix" if matrix_nodes else "T/R/S"))
    check(model.has_skeleton and model.bone_count == 1, "model has one bone")
    check(sorted(model.animation_clips) == ["grow", "move", "turn"], "three clips")
    rest_bb, rest_pts = draw(model, 0, None)
    check(rest_bb is not None, "rest pose draws (%s)" % (rest_bb,))
    rw, rh = rest_bb[2] - rest_bb[0], rest_bb[3] - rest_bb[1]
    check(rh > 2 * rw, "rest pose is the authored tall box (%dx%d)" % (rw, rh))
    for i, clip in enumerate(("move", "turn", "grow"), 1):
        bb, pts = draw(model, i, clip)
        check(bb == rest_bb and len(pts) == len(rest_pts),
              "clip %r animating one channel draws the rest pose: bbox %s (%d px) vs rest %s (%d px)"
              % (clip, bb, len(pts), rest_bb, len(rest_pts)))
print("PASS")
sys.exit(0)
