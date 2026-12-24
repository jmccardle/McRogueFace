"""#791 part 3: Model3D.from_mesh(bones=, joints=, weights=) builds a skinned model.

At the rest pose it draws exactly as the same mesh unskinned; its bones pose like a glTF
skeleton's; bad skeletons and weights raise.
"""
import array
import math
import os
import sys

import mcrfpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _vp3d_pixels import make_viewport, shot, mask_bbox  # noqa: E402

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


def box(cx, cy, cz, hx, hy, hz, base):
    """8 corners and 6 quads (counter-clockwise from outside), indices offset by base."""
    v = [(cx + sx * hx, cy + sy * hy, cz + sz * hz)
         for sx in (-1, 1) for sy in (-1, 1) for sz in (-1, 1)]
    # corner index = (sx>0)*4 + (sy>0)*2 + (sz>0)
    quads = [(4, 6, 7, 5), (0, 1, 3, 2), (2, 3, 7, 6), (0, 4, 5, 1), (1, 5, 7, 3), (0, 2, 6, 4)]
    return v, [tuple(base + i for i in q) for q in quads]


# Two boxes stacked: a lower one on bone "root", an upper one on bone "top" (parent root, 1 up)
verts, faces, joints, weights = [], [], [], []
for k, (cy, bone) in enumerate(((0.5, 0), (1.5, 1))):
    v, f = box(0, cy, 0, 0.2, 0.45, 0.2, len(verts))
    verts += v
    faces += f
    joints += [(bone,)] * 8
    weights += [(1.0,)] * 8
BONES = [("root", -1), ("top", 0, (0.0, 1.0, 0.0))]

plain = mcrfpy.Model3D.from_mesh(verts, faces, name="plain")
skinned = mcrfpy.Model3D.from_mesh(verts, faces, name="skinned", bones=BONES, joints=joints,
                                   weights=weights)
check(skinned.has_skeleton and skinned.bone_count == 2, "skinned from_mesh has a skeleton")
check(skinned.bone_names == ("root", "top") and skinned.bone_parents == (-1, 0), "bone names and parents")
check(skinned.bone_rest[1][0] == (0.0, 1.0, 0.0) and skinned.bone_rest[1][1] == (0.0, 0.0, 0.0, 1.0),
      "rest transforms as given, defaults filled (%r)" % (skinned.bone_rest[1],))
check(skinned.vertex_count == plain.vertex_count and skinned.triangle_count == plain.triangle_count
      and skinned.bounds == plain.bounds, "same geometry as the unskinned mesh")

_n = [0]


def draw(model, setup=None):
    _n[0] += 1
    vp = make_viewport("fms%d" % _n[0], (0.0, 1.0, -5.0), (0.0, 1.0, 0.0))
    vp.add_layer("empty")
    e = mcrfpy.Entity3D(model=model)
    vp.entities.append(e)
    e.world_x, e.world_y, e.world_z = 0.0, 0.0, 0.0
    if setup:
        setup(e)
    bb, pts = mask_bbox(shot())
    return bb, set(pts)


p_bb, p_pts = draw(plain)
s_bb, s_pts = draw(skinned)
check(p_bb is not None and s_bb == p_bb and s_pts == p_pts,
      "at the rest pose the skinned mesh draws as the unskinned one (%s vs %s)" % (s_bb, p_bb))
r_bb, r_pts = draw(skinned, lambda e: e.set_bone_pose("root", rotation=zrot(0.0)))
check(r_pts == p_pts, "an identity pose (skinned path) draws the same pixels")
t_bb, t_pts = draw(skinned, lambda e: e.set_bone_pose("top", rotation=zrot(90)))
check(t_bb != p_bb and t_bb[2] - t_bb[0] > p_bb[2] - p_bb[0] + 10,
      "posing 'top' bends the upper box (%s vs %s)" % (t_bb, p_bb))

# Buffers: joints uint32 and weights float32, 4 per vertex
jbuf = array.array("I", [j for (b,) in joints for j in (b, 0, 0, 0)])
wbuf = array.array("f", [w for _ in weights for w in (1.0, 0.0, 0.0, 0.0)])
skinned_buf = mcrfpy.Model3D.from_mesh(verts, faces, bones=BONES, joints=jbuf, weights=wbuf)
b_bb, b_pts = draw(skinned_buf, lambda e: e.set_bone_pose("top", rotation=zrot(90)))
check(b_pts == t_pts, "joints / weights as buffers build the same model")

# Weights are normalised; a blend of two bones
two = mcrfpy.Model3D.from_mesh(verts, faces, bones=BONES, joints=[(0, 1)] * 16,
                               weights=[(2.0, 2.0)] * 16)
check(two.has_skeleton, "two-bone weights (2, 2) are accepted and normalised")

# Errors
def fm(**k):
    args = dict(bones=BONES, joints=joints, weights=weights)
    args.update(k)
    return mcrfpy.Model3D.from_mesh(verts, faces, **args)


check(raises(ValueError, fm, bones=[("b%d" % i, i - 1) for i in range(65)]), "65 bones: ValueError")
check(fm(bones=[("b%d" % i, i - 1) for i in range(64)]).bone_count == 64, "64 bones build")
check(raises(ValueError, fm, bones=[("root", -1), ("top", 1)]), "a bone its own parent: ValueError")
check(raises(ValueError, fm, bones=[("root", 1), ("top", 0)]), "a forward parent (a cycle): ValueError")
check(raises(ValueError, fm, bones=[("root", -1), ("top", -2)]), "parent -2: ValueError")
check(raises(ValueError, fm, bones=[("a", -1), ("a", 0)]), "a repeated bone name: ValueError")
check(raises(ValueError, fm, bones=[]), "empty bones: ValueError")
check(raises(TypeError, fm, bones=[("root",)]), "a bone without a parent: TypeError")
check(raises(TypeError, fm, bones=[(3, -1), ("top", 0)]), "a non-str name: TypeError")
check(raises(ValueError, fm, bones=[("root", -1, (0, 0, 0), (0, 0, 0, 0)), ("top", 0)]),
      "a zero rest rotation: ValueError")
check(raises(ValueError, fm, bones=[("root", -1, (0, math.nan, 0)), ("top", 0)]), "a nan rest translation: ValueError")
check(raises(ValueError, fm, bones=[("root", -1, None, None, (1, 0, 1)), ("top", 0)]), "a zero rest scale: ValueError")
check(raises(IndexError, fm, joints=[(2,)] * 16), "a joint naming a missing bone: IndexError")
check(raises(IndexError, fm, joints=jbuf[:-4] + array.array("I", [0, 0, 0, 7])),
      "a buffer joint naming a missing bone (weight 0 too): IndexError")
check(raises(ValueError, fm, weights=[(0.0,)] * 16), "all-zero weights: ValueError")
check(raises(ValueError, fm, weights=[(-1.0,)] * 16), "a negative weight: ValueError")
check(raises(ValueError, fm, weights=[(math.inf,)] * 16), "an inf weight: ValueError")
check(raises(ValueError, fm, joints=joints[:-1]), "joints not one per vertex: ValueError")
check(raises(ValueError, fm, joints=[(0, 1)] * 16), "joints and weights of different lengths: ValueError")
check(raises(ValueError, fm, joints=[(0, 1, 0, 1, 0)] * 16, weights=[(1, 1, 1, 1, 1)] * 16),
      "5 joints per vertex: ValueError")
check(raises(ValueError, mcrfpy.Model3D.from_mesh, verts, faces, bones=BONES), "bones alone: ValueError")
check(raises(ValueError, mcrfpy.Model3D.from_mesh, verts, faces, joints=joints, weights=weights),
      "joints and weights without bones: ValueError")

if fails:
    print("FAIL: %d check(s)" % len(fails))
    sys.exit(1)
print("PASS")
sys.exit(0)
