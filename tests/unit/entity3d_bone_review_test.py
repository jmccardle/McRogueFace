"""#791 review fixes: bone values are checked, negative scales kept, pending animations
stopped, joint buffers kept integral, all-digit bone names refused in from_mesh.
"""
import array
import math
import os
import sys
import tempfile

import mcrfpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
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


def close(a, b, eps=1e-4):
    return a is not None and all(abs(x - y) < eps for x, y in zip(a, b))


IDENT = (0.0, 0.0, 0.0, 1.0)
NAN, INF = float("nan"), float("inf")
tmp = tempfile.mkdtemp(prefix="mcrf791r_")
model = mcrfpy.Model3D(write_skinned_gltf(
    os.path.join(tmp, "m.gltf"),
    [("b0", -1, (0, 0, 0), IDENT, (-1, 1, 1)), ("b1", 0, (0, 1, 0), IDENT, (1, 1, 1))],
    [((0, 0.5, 0), (0.1, 0.4, 0.1), 0), ((0, 1.5, 0), (0.1, 0.4, 0.1), 1)]))
mcrfpy.current_scene = mcrfpy.Scene("bone_review")


def entity():
    return mcrfpy.Entity3D(model=model)


# 1. Non-finite values, buffers and sequences, every component
e = entity()
for kw, bad in (("translations", [0, NAN, 0]), ("rotations", [INF, 0, 0, 1]),
                ("rotations", [NAN, 0, 0, 1]), ("scales", [1, INF, 1])):
    msg = raises(ValueError, e.set_bone_poses, array.array("I", [1]), **{kw: array.array("f", bad)})
    check(msg is not None and "finite" in msg and "b1" in msg and "zero" not in msg,
          "set_bone_poses %s=%r (float32 buffer) raises naming the bone: %r" % (kw, bad, msg))
check(e.get_bone_pose(1) == (None, None, None), "nothing was stored")
for kw, bad in (("translation", (0, NAN, 0)), ("rotation", (NAN, 0, 0, 1)), ("scale", (1, 1, INF))):
    msg = raises(ValueError, e.set_bone_pose, "b1", **{kw: bad})
    check(msg is not None and "finite" in msg and "zero" not in msg,
          "set_bone_pose %s=%r raises: %r" % (kw, bad, msg))

# 6. Scale: any non-zero finite factor, negative kept (decomposed glTF rest scales are)
check(close(model.bone_rest[0][2], (-1, 1, 1)), "a negative rest scale is kept (%r)" % (model.bone_rest[0][2],))
e = entity()
e.set_bone_pose("b1", scale=(-2.0, 1.0, 1.0))
check(close(e.get_bone_pose("b1")[2], (-2, 1, 1)), "set_bone_pose keeps a negative scale")
e.set_bone_poses([1], scales=array.array("f", [1, -3, 1]))
check(close(e.get_bone_pose(1)[2], (1, -3, 1)), "set_bone_poses keeps a negative scale")
check(raises(ValueError, e.set_bone_pose, "b1", scale=(0, 1, 1)), "a zero scale factor raises")
e = entity()
a = e.animate("bone[b0].scale", (-3.0, 1.0, 1.0), 1.0)
mcrfpy.step(0.5)
check(close(e.get_bone_pose(0)[2], (-2, 1, 1)), "animate from a negative rest scale is not clamped (%r)"
      % (e.get_bone_pose(0)[2],))
mcrfpy.step(0.5)
check(close(e.get_bone_pose(0)[2], (-3, 1, 1)), "and ends at a negative scale")
check(raises(ValueError, e.animate, "bone[b0].scale", (0.0, 1.0, 1.0), 1.0), "animating to a zero scale raises")

# 4. An animation started inside an animation callback (pending) is stopped too
e = entity()
f = mcrfpy.Frame()
mcrfpy.current_scene.children.append(f)
started = []


def cb(*_):
    started.append(e.animate("bone[b1].rotation", (0.0, 0.0, 1.0, 0.0), 1.0))
    e.set_bone_pose("b1", rotation=IDENT)


f.animate("x", 10.0, 0.1, callback=cb)
mcrfpy.step(0.1)
mcrfpy.step(0.5)
mcrfpy.step(0.6)
check(len(started) == 1 and close(e.get_bone_pose(1)[0], IDENT),
      "set_bone_pose in the same callback stopped the pending animation (%r)" % (e.get_bone_pose(1)[0],))

# 2. from_mesh joint buffers stay integers
V = [(0, 0, 0), (1, 0, 0), (0, 1, 0)]
F = [(0, 1, 2)]
B = [("root", -1)]
W = array.array("f", [1, 0, 0, 0] * 3)
for big in (4294967295, (1 << 24) + 1):
    J = array.array("I", [0, 0, 0, 0] * 2 + [big, 0, 0, 0])
    check(raises(IndexError, mcrfpy.Model3D.from_mesh, V, F, bones=B, joints=J, weights=W),
          "a joint buffer value %d raises IndexError" % big)

# 7. from_mesh refuses an all-digit bone name (bone[NAME] reads it as an index)
check(raises(ValueError, mcrfpy.Model3D.from_mesh, V, F, bones=[("12", -1)], joints=[(0,)] * 3,
             weights=[(1.0,)] * 3), "an all-digit bone name raises ValueError")
check(mcrfpy.Model3D.from_mesh(V, F, bones=[("arm2", -1)], joints=[(0,)] * 3,
                               weights=[(1.0,)] * 3).bone_names == ("arm2",), "a name with digits is fine")
check(mcrfpy.Model3D.from_mesh(V, F, bones=[("root", -1, None, None, (-1, 1, 1))], joints=[(0,)] * 3,
                               weights=[(1.0,)] * 3).bone_rest[0][2] == (-1.0, 1.0, 1.0),
      "from_mesh accepts a negative rest scale")

if fails:
    print("FAIL: %d check(s)" % len(fails))
    sys.exit(1)
print("PASS")
sys.exit(0)
