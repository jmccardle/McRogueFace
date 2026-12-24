"""#791: posing a skinned model's bones from Python (set_bone_pose, set_bone_poses,
clear_bone_pose, get_bone_pose), the pose over a playing clip, and culling of a posed entity.

The model is a chain of three bones up +Y (b0 at the origin, b1 and b2 one unit above their
parents), each skinning a box of its own segment.
"""
import array
import math
import os
import sys
import tempfile

import mcrfpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _vp3d_pixels import make_viewport, shot, mask_bbox  # noqa: E402
from _skin_gltf import write_skinned_gltf  # noqa: E402

fails = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        fails.append(msg)


def raises(exc, fn, *a, **k):
    try:
        fn(*a, **k)
    except exc as e:
        return str(e) or exc.__name__
    except Exception as e:  # noqa: BLE001
        print("    (raised %s: %s)" % (type(e).__name__, e))
        return None
    return None


def zrot(deg):
    h = math.radians(deg) / 2
    return (0.0, 0.0, math.sin(h), math.cos(h))


IDENT = (0.0, 0.0, 0.0, 1.0)
tmp = tempfile.mkdtemp(prefix="mcrf791p_")
BONES = [("b0", -1, (0, 0, 0), IDENT, (1, 1, 1)),
         ("b1", 0, (0, 1, 0), IDENT, (1, 1, 1)),
         ("b2", 1, (0, 1, 0), IDENT, (1, 1, 1))]
BOXES = [((0, 0.5, 0), (0.15, 0.45, 0.15), 0),
         ((0, 1.5, 0), (0.15, 0.45, 0.15), 1),
         ((0, 2.5, 0), (0.15, 0.45, 0.15), 2)]
CLIPS = {"bend": [(1, "rotation", [0.0, 1.0], [IDENT, zrot(90)])]}
model = mcrfpy.Model3D(write_skinned_gltf(os.path.join(tmp, "chain.gltf"), BONES, BOXES, CLIPS))
check(model.bone_names == ("b0", "b1", "b2"), "chain model loads")

_n = [0]


def scene(entities_setup, cam=(0.0, 1.5, -7.0), target=(0.0, 1.5, 0.0)):
    """A viewport with one entity per setup callable (each gets the entity); returns the
    screenshot's bbox and pixel set."""
    _n[0] += 1
    vp = make_viewport("bp%d" % _n[0], cam, target)
    vp.add_layer("empty")
    ents = []
    for setup in entities_setup:
        e = mcrfpy.Entity3D(model=model)
        vp.entities.append(e)
        e.world_x, e.world_y, e.world_z = 0.0, 0.0, 0.0
        setup(e)
        ents.append(e)
    bb, pts = mask_bbox(shot())
    return bb, set(pts), ents


def nothing(e):
    pass


rest_bb, rest_pts, _ = scene([nothing])
check(rest_bb is not None and rest_bb[3] - rest_bb[1] > 3 * (rest_bb[2] - rest_bb[0]),
      "rest pose: a tall chain %s" % (rest_bb,))

# --- posing moves the silhouette; clearing restores it ----------------------------------------
bent_bb, bent_pts, (e,) = scene([lambda e: e.set_bone_pose("b1", rotation=zrot(90))])
check(bent_bb != rest_bb and bent_bb[2] - bent_bb[0] > rest_bb[2] - rest_bb[0] + 10,
      "b1 turned 90 degrees: the upper chain lies sideways %s" % (bent_bb,))
check(e.get_bone_pose("b1")[0] is not None and e.get_bone_pose(1)[1] is None,
      "get_bone_pose: rotation set, translation not (%r)" % (e.get_bone_pose(1),))
e.clear_bone_pose("b1")
bb, pts = mask_bbox(shot())
check(bb == rest_bb and set(pts) == rest_pts, "clear_bone_pose(name) restores the rest pose")
e.set_bone_pose(1, rotation=zrot(90))
e.set_bone_pose(2, translation=(0.0, 1.0, 0.0))
e.clear_bone_pose()
bb, pts = mask_bbox(shot())
check(bb == rest_bb and set(pts) == rest_pts, "clear_bone_pose() clears every bone")
check(e.get_bone_pose("b1") == (None, None, None), "nothing held after clear_bone_pose()")

# --- a parent bone moves its children ---------------------------------------------------------
parent_bb, parent_pts, _ = scene([lambda e: e.set_bone_pose("b0", translation=(1.0, 0.0, 0.0))])
check(parent_bb[1] == rest_bb[1] and parent_bb[3] == rest_bb[3]
      and abs((parent_bb[2] - parent_bb[0]) - (rest_bb[2] - rest_bb[0])) <= 1
      and parent_bb[0] != rest_bb[0],
      "moving the root bone moves the whole chain (rest %s, moved %s)" % (rest_bb, parent_bb))

# --- two entities sharing one model hold different poses --------------------------------------
_, solo_a, _ = scene([lambda e: e.set_bone_pose("b1", rotation=zrot(90))])
_, solo_b, _ = scene([lambda e: e.set_bone_pose("b1", rotation=zrot(-90))])
_, both, (ea, eb) = scene([lambda e: e.set_bone_pose("b1", rotation=zrot(90)),
                           lambda e: e.set_bone_pose("b1", rotation=zrot(-90))])
check(both == (solo_a | solo_b) and solo_a != solo_b,
      "two entities of one model draw their own poses (%d + %d -> %d px)"
      % (len(solo_a), len(solo_b), len(both)))
check(ea.get_bone_pose("b1")[0] != eb.get_bone_pose("b1")[0], "each entity holds its own pose")

# --- the pose over a clip: per component ---------------------------------------------------------
def clip_then_translate(e):
    e.anim_clip = "bend"
    e.anim_paused = True
    e.anim_time = 1.0          # the clip turns b1 by 90 degrees
    e.set_bone_pose("b1", translation=(0.0, 1.5, 0.0))


def same_by_pose(e):
    e.set_bone_pose("b1", rotation=zrot(90), translation=(0.0, 1.5, 0.0))


a_bb, a_pts, _ = scene([clip_then_translate])
b_bb, b_pts, _ = scene([same_by_pose])
check(a_bb == b_bb and a_pts == b_pts,
      "a translation pose over a playing clip keeps the clip's rotation (%s vs %s)" % (a_bb, b_bb))
c_bb, c_pts, _ = scene([lambda e: (clip_then_translate(e), e.set_bone_pose("b1", rotation=IDENT))])
d_bb, d_pts, _ = scene([lambda e: e.set_bone_pose("b1", translation=(0.0, 1.5, 0.0))])
check(c_bb == d_bb and c_pts == d_pts, "a rotation pose replaces the clip's rotation")
clip_bb, clip_pts, (ec,) = scene([lambda e: (setattr(e, "anim_clip", "bend"),
                                             setattr(e, "anim_paused", True),
                                             setattr(e, "anim_time", 1.0))])
ec.set_bone_pose("b2", translation=(0.0, 1.0, 0.0))   # the rest value: no visible change
ec.clear_bone_pose()
bb, pts = mask_bbox(shot())
check(bb == clip_bb and set(pts) == clip_pts, "clearing the pose shows the clip again")

# --- bulk: set_bone_poses == the single calls; buffers and sequences ----------------------------
def singles(e):
    e.set_bone_pose(1, rotation=zrot(30), translation=(0.2, 1.0, 0.0))
    e.set_bone_pose(2, rotation=zrot(45), translation=(0.0, 1.0, 0.0))


def bulk_seq(e):
    e.set_bone_poses([1, 2], rotations=[zrot(30), zrot(45)],
                     translations=[(0.2, 1.0, 0.0), (0.0, 1.0, 0.0)])


def bulk_buf(e):
    e.set_bone_poses(array.array("I", [1, 2]), rotations=array.array("f", zrot(30) + zrot(45)),
                     translations=array.array("f", [0.2, 1.0, 0.0, 0.0, 1.0, 0.0]))


s_bb, s_pts, _ = scene([singles])
q_bb, q_pts, _ = scene([bulk_seq])
f_bb, f_pts, _ = scene([bulk_buf])
check(s_pts == q_pts == f_pts and s_pts != rest_pts,
      "set_bone_poses (sequences, float32 buffers) draws as the single calls")

# --- errors ---------------------------------------------------------------------------------------
e = mcrfpy.Entity3D(model=model)
check(raises(ValueError, e.set_bone_pose, "nope", rotation=IDENT), "unknown bone name: ValueError")
check(raises(ValueError, e.set_bone_pose, 3, rotation=IDENT), "bone index out of range: ValueError")
check(raises(TypeError, e.set_bone_pose, 1.5, rotation=IDENT), "a float bone: TypeError")
check(raises(ValueError, e.set_bone_pose, 1), "no component: ValueError")
check(raises(ValueError, e.set_bone_pose, 1, rotation=(0, 0, 1)), "rotation of 3 numbers: ValueError")
check(raises(ValueError, e.set_bone_pose, 1, rotation=(0, 0, 0, 0)), "zero quaternion: ValueError")
check(raises(ValueError, e.set_bone_pose, 1, translation=(0, math.nan, 0)), "nan translation: ValueError")
check(raises(ValueError, e.set_bone_pose, 1, translation=(0, math.inf, 0)), "inf translation: ValueError")
check(raises(ValueError, e.set_bone_pose, 1, scale=(1, 0, 1)), "zero scale: ValueError")
check(raises(TypeError, e.set_bone_pose, 1, translation="abc"), "a str translation: TypeError")
check(raises(ValueError, e.set_bone_poses, [0, 1], rotations=[IDENT]), "rotations shorter than indices: ValueError")
check(raises(ValueError, e.set_bone_poses, [0, 5], translations=[(0, 0, 0)] * 2), "an index that is no bone: ValueError")
check(raises(ValueError, e.set_bone_poses, array.array("I", [0]), rotations=array.array("f", [0, 0, 0])),
      "a 3-float rotation buffer: ValueError")
check(raises(ValueError, e.set_bone_poses, [0], scales=[(1, 1, 0)]), "a zero bulk scale factor: ValueError")
check(raises(ValueError, e.set_bone_poses, [0]), "set_bone_poses with no component: ValueError")
check(e.get_bone_pose(0) == (None, None, None) and e.get_bone_pose(1) == (None, None, None),
      "a refused call set nothing")
e.set_bone_pose(1, rotation=(0, 0, 2, 0))
check(e.get_bone_pose(1)[0] == (0.0, 0.0, 1.0, 0.0), "a rotation is made unit length")
plain = mcrfpy.Entity3D(model=mcrfpy.Model3D.cube())
check(raises(ValueError, plain.set_bone_pose, 0, rotation=IDENT), "a model with no skeleton: ValueError")
nomodel = mcrfpy.Entity3D()
check(raises(ValueError, nomodel.set_bone_poses, [0], rotations=[IDENT]), "no model: ValueError")
nomodel.clear_bone_pose()   # nothing to clear: fine
e.model = mcrfpy.Model3D(write_skinned_gltf(os.path.join(tmp, "chain2.gltf"), BONES, BOXES))
check(e.get_bone_pose(1) == (None, None, None), "a new model drops the pose")

# --- culling: a pose that reaches out of the rest bounds is not culled --------------------------
# The camera looks at x = 6, where only the posed chain reaches: the rest bounds are out of view.
far_cam, far_target = (6.0, 1.5, -5.0), (6.0, 1.5, 0.0)
bb, pts, _ = scene([nothing], far_cam, far_target)
check(bb is None, "the rest pose is out of view there")
bb, pts, _ = scene([lambda e: e.set_bone_pose("b0", translation=(6.0, 0.0, 0.0))], far_cam, far_target)
check(bb is not None and len(pts) > 100, "a pose reaching into view is drawn, not culled (%s, %d px)"
      % (bb, len(pts)))

if fails:
    print("FAIL: %d check(s)" % len(fails))
    sys.exit(1)
print("PASS")
sys.exit(0)
