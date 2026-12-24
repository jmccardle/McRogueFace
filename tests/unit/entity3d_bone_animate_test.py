"""#791: bone pose components are animate() properties.

"bone[NAME].rotation" slerps (shortest path), ".translation" and ".scale" lerp; NAME is a bone
name or an index, and both spell one claim (normalised to the index). An animation writes into
the pose layer; set_bone_pose / clear_bone_pose on a held component stops it.
"""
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


def zrot(deg):
    h = math.radians(deg) / 2
    return (0.0, 0.0, math.sin(h), math.cos(h))


def close(a, b, eps=1e-4):
    return a is not None and all(abs(x - y) < eps for x, y in zip(a, b))


IDENT = (0.0, 0.0, 0.0, 1.0)
tmp = tempfile.mkdtemp(prefix="mcrf791a_")
model = mcrfpy.Model3D(write_skinned_gltf(
    os.path.join(tmp, "chain.gltf"),
    [("b0", -1, (0, 0, 0), IDENT, (1, 1, 1)), ("b1", 0, (0, 1, 0), IDENT, (1, 1, 1))],
    [((0, 0.5, 0), (0.1, 0.4, 0.1), 0), ((0, 1.5, 0), (0.1, 0.4, 0.1), 1)],
    {"bend": [(1, "rotation", [0.0, 1.0], [IDENT, zrot(90)])]}))


def entity():
    return mcrfpy.Entity3D(model=model)


# rotation: slerp from the current value (rest) to the target
e = entity()
anim = e.animate("bone[b1].rotation", zrot(90), 1.0)
mcrfpy.step(0.5)
check(close(e.get_bone_pose("b1")[0], zrot(45)), "half way: 45 degrees (%r)" % (e.get_bone_pose(1)[0],))
mcrfpy.step(0.6)
check(close(e.get_bone_pose("b1")[0], zrot(90)), "at the end: 90 degrees")
check(anim.property == "bone[1].rotation", "the property is normalised to the index (%r)" % anim.property)

# shortest path: from +170 to -170 degrees goes through 180, not through 0
e = entity()
e.set_bone_pose("b1", rotation=zrot(170))
e.animate("bone[1].rotation", zrot(-170), 1.0)
mcrfpy.step(0.5)
q = e.get_bone_pose(1)[0]
check(close(q, zrot(180)) or close(q, tuple(-c for c in zrot(180))),
      "slerp takes the shortest path (+170 -> -170 passes 180: %r)" % (q,))

# translation and scale lerp; index spelling
e = entity()
e.animate("bone[1].translation", (2.0, 1.0, 0.0), 1.0)
e.animate("bone[b1].scale", (3.0, 1.0, 1.0), 1.0)
mcrfpy.step(0.5)
check(close(e.get_bone_pose(1)[1], (1.0, 1.0, 0.0)), "translation lerps from rest (%r)" % (e.get_bone_pose(1)[1],))
check(close(e.get_bone_pose(1)[2], (2.0, 1.0, 1.0)), "scale lerps from rest (%r)" % (e.get_bone_pose(1)[2],))
mcrfpy.step(0.6)

# delta
e = entity()
e.set_bone_pose(1, translation=(1.0, 1.0, 0.0))
e.animate("bone[1].translation", (1.0, 0.0, 0.0), 1.0, delta=True)
mcrfpy.step(1.1)
check(close(e.get_bone_pose(1)[1], (2.0, 1.0, 0.0)), "delta translation adds (%r)" % (e.get_bone_pose(1)[1],))

# the start value over a playing clip is what the clip shows there
e = entity()
e.anim_clip = "bend"
e.anim_paused = True
e.anim_time = 1.0
e.animate("bone[b1].rotation", IDENT, 1.0)
mcrfpy.step(0.5)
check(close(e.get_bone_pose(1)[0], zrot(45)), "starts from the clip's rotation (%r)" % (e.get_bone_pose(1)[0],))
mcrfpy.step(0.6)

# a name and its index are one claim
e = entity()
e.animate("bone[b1].rotation", zrot(90), 1.0)
check(raises(RuntimeError, e.animate, "bone[1].rotation", zrot(10), 1.0, conflict_mode="error"),
      "the index spelling conflicts with the name spelling")
check(e.animate("bone[1].translation", (0, 1, 0), 1.0, conflict_mode="error") is not None,
      "another component of the same bone is a separate claim")
mcrfpy.step(1.1)

# set_bone_pose / clear_bone_pose on a held component stop its animation
e = entity()
a = e.animate("bone[b1].rotation", zrot(90), 1.0)
t = e.animate("bone[b1].translation", (0.0, 3.0, 0.0), 1.0)
mcrfpy.step(0.25)
e.set_bone_pose("b1", rotation=zrot(-30))
mcrfpy.step(0.5)
check(close(e.get_bone_pose(1)[0], zrot(-30)), "set_bone_pose stopped the rotation animation")
check(t.is_complete is False and e.get_bone_pose(1)[1][1] > 1.5,
      "the translation animation (another component) still runs (%r)" % (e.get_bone_pose(1)[1],))
e.clear_bone_pose(1)
mcrfpy.step(0.5)
check(e.get_bone_pose(1) == (None, None, None), "clear_bone_pose stopped the translation animation")

# a bulk set stops the animations of the components it sets
e = entity()
e.animate("bone[1].rotation", zrot(90), 1.0)
mcrfpy.step(0.25)
e.set_bone_poses([1], rotations=[IDENT])
mcrfpy.step(0.5)
check(close(e.get_bone_pose(1)[0], IDENT), "set_bone_poses stopped the animation")

# loop and ping-pong easing, callback
seen = []
e = entity()
e.animate("bone[1].scale", (2.0, 2.0, 2.0), 1.0, easing=mcrfpy.Easing.PING_PONG,
          callback=lambda tgt, prop, val: seen.append((prop, val)))
mcrfpy.step(0.5)
check(close(e.get_bone_pose(1)[2], (2.0, 2.0, 2.0)), "ping-pong peaks at the target")
mcrfpy.step(0.6)
check(close(e.get_bone_pose(1)[2], (1.0, 1.0, 1.0)), "ping-pong returns to the start")
check(len(seen) == 1 and seen[0][0] == "bone[1].scale" and close(seen[0][1], (1.0, 1.0, 1.0)),
      "the callback gets (target, property, final value): %r" % (seen,))
e = entity()
la = e.animate("bone[1].translation", (0.0, 2.0, 0.0), 1.0, loop=True)
mcrfpy.step(1.25)
check(close(e.get_bone_pose(1)[1], (0.0, 1.25, 0.0)) and not la.is_complete,
      "loop restarts from the start (%r)" % (e.get_bone_pose(1)[1],))
la.stop()

# errors
e = entity()
check(raises(ValueError, e.animate, "bone[nope].rotation", IDENT, 1.0), "unknown bone name: ValueError")
check(raises(ValueError, e.animate, "bone[7].rotation", IDENT, 1.0), "index out of range: ValueError")
check(raises(ValueError, e.animate, "bone[b1].colour", IDENT, 1.0), "unknown component: ValueError")
check(raises(TypeError, e.animate, "bone[b1].rotation", 1.0, 1.0), "a number for a rotation: TypeError")
check(raises(ValueError, e.animate, "bone[b1].rotation", (0, 0, 1), 1.0), "3 numbers for a rotation: ValueError")
check(raises(ValueError, e.animate, "bone[b1].rotation", (0, 0, 0, 0), 1.0), "zero quaternion: ValueError")
check(raises(ValueError, e.animate, "bone[b1].scale", (1, 0, 1), 1.0), "scale ending at 0: ValueError")
check(raises(ValueError, e.animate, "bone[b1].translation", (0, math.nan, 0), 1.0), "nan: ValueError")
plain = mcrfpy.Entity3D(model=mcrfpy.Model3D.cube())
check(raises(ValueError, plain.animate, "bone[0].rotation", IDENT, 1.0), "no skeleton: ValueError")

if fails:
    print("FAIL: %d check(s)" % len(fails))
    sys.exit(1)
print("PASS")
sys.exit(0)
