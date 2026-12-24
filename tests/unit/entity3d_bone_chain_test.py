"""#791 x #797: bone properties as AnimationChain / AnimationGroup steps.

A step (entity, "bone[NAME].rotation", quat, dur) runs as animate() would (the chain builds
its steps through mcrf::animate), and a bone's name and its index are ONE claim across
animate() and the chains, since the property is normalised to "bone[<index>].<component>"
inside the Animation, which is where AnimationManager takes its claim keys.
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


def zrot(deg):
    h = math.radians(deg) / 2
    return (0.0, 0.0, math.sin(h), math.cos(h))


def close(a, b, eps=1e-4):
    return a is not None and all(abs(x - y) < eps for x, y in zip(a, b))


def rot(e, bone):
    return e.get_bone_pose(bone)[0]


IDENT = (0.0, 0.0, 0.0, 1.0)
tmp = tempfile.mkdtemp(prefix="mcrf791c_")
model = mcrfpy.Model3D(write_skinned_gltf(
    os.path.join(tmp, "chain.gltf"),
    [("b0", -1, (0, 0, 0), IDENT, (1, 1, 1)), ("b1", 0, (0, 1, 0), IDENT, (1, 1, 1))],
    [((0, 0.5, 0), (0.1, 0.4, 0.1), 0), ((0, 1.5, 0), (0.1, 0.4, 0.1), 1)]))
mcrfpy.current_scene = mcrfpy.Scene("bone_chain")


def entity():
    return mcrfpy.Entity3D(model=model)


# A chain of bone steps: rotation by name, then translation by index; a group of two bones.
e = entity()
done = []
chain = mcrfpy.AnimationChain((e, "bone[b1].rotation", zrot(90), 1.0),
                              (e, "bone[1].translation", (0.0, 2.0, 0.0), 1.0),
                              callback=lambda: done.append(1)).start()
mcrfpy.step(0.5)
check(close(rot(e, "b1"), zrot(45)), "chain step 1 slerps half way (%r)" % (rot(e, "b1"),))
mcrfpy.step(0.5)
check(close(rot(e, "b1"), zrot(90)), "chain step 1 ends at its target")
mcrfpy.step(0.5)
check(close(e.get_bone_pose(1)[1], (0.0, 1.5, 0.0)), "chain step 2 lerps the translation (%r)"
      % (e.get_bone_pose(1)[1],))
mcrfpy.step(0.5)
check(done == [1] and not chain.running, "the chain ends and calls back")

e = entity()
group = mcrfpy.AnimationGroup((e, "bone[b0].rotation", zrot(30), 1.0),
                              (e, "bone[b1].scale", (2.0, 2.0, 2.0), 1.0)).start()
mcrfpy.step(1.0)
check(close(rot(e, 0), zrot(30)) and close(e.get_bone_pose(1)[2], (2.0, 2.0, 2.0)),
      "a group poses two bones at once")

# The same bone by name and by index in one group is the same (target, property): refused.
e = entity()
try:
    mcrfpy.AnimationGroup((e, "bone[b1].rotation", zrot(30), 1.0),
                          (e, "bone[1].rotation", zrot(60), 1.0)).start()
    check(False, "a group naming one bone by name and index is refused")
except ValueError as err:
    check(True, "a group naming one bone by name and index is refused (%s)" % err)

# animate() by index on a component a chain's step holds by name cancels that step only (#800).
e = entity()
chain = mcrfpy.AnimationChain((e, "bone[b1].rotation", zrot(90), 1.0),
                              (e, "bone[b1].scale", (2.0, 2.0, 2.0), 1.0)).start()
mcrfpy.step(0.25)
e.animate("bone[1].rotation", zrot(-90), 1.0)
check(chain.running, "animate('bone[1].rotation') leaves a chain holding 'bone[b1].rotation' running")
mcrfpy.step(1.25)
check(close(e.get_bone_pose(1)[2], (1.5, 1.5, 1.5)),
      "the cancelled step's slot ended on time and the scale step runs (%r)" % (e.get_bone_pose(1)[2],))
chain.stop()

# ... and conflict_mode='error' by index on a chain's name claim raises.
e = entity()
chain = mcrfpy.AnimationChain((e, "bone[b1].rotation", zrot(90), 1.0)).start()
try:
    e.animate("bone[1].rotation", zrot(-90), 1.0, conflict_mode="error")
    check(False, "conflict_mode='error' by index on a name-held claim raises")
except RuntimeError as err:
    check(chain.running, "conflict_mode='error' by index on a name-held claim raises (%s)" % err)
chain.stop()

# A chain by index replaces a running animate() by name.
e = entity()
before = len(mcrfpy.animations)
old = e.animate("bone[b1].rotation", zrot(40), 1.0)
mcrfpy.AnimationChain((e, "bone[1].rotation", zrot(90), 1.0)).start()
check(old.is_complete and len(mcrfpy.animations) == before,
      "a chain's start() by index replaced the animate() by name")
check(close(rot(e, 1), zrot(40)), "the replaced animation jumped to its end first")

# A later chain on another component of the same bone is a separate claim.
e = entity()
a = mcrfpy.AnimationChain((e, "bone[b1].rotation", zrot(90), 1.0)).start()
b = mcrfpy.AnimationChain((e, "bone[1].scale", (2.0, 2.0, 2.0), 1.0)).start()
check(a.running and b.running, "rotation and scale of one bone are separate claims")
a.stop(); b.stop()

# set_bone_pose on a chain-held component: the chain's current step is cancelled (#800: only it).
e = entity()
chain = mcrfpy.AnimationChain((e, "bone[b1].rotation", zrot(90), 1.0), mcrfpy.delay(1.0)).start()
mcrfpy.step(0.25)
e.set_bone_pose("b1", rotation=zrot(10))
check(chain.running, "set_bone_pose cancels the step, not the chain")
mcrfpy.step(1.0)
check(close(rot(e, "b1"), zrot(10)), "set_bone_pose wins over a chain step (%r)" % (rot(e, "b1"),))
chain.stop()

if fails:
    print("FAIL: %d check(s)" % len(fails))
    sys.exit(1)
print("PASS")
sys.exit(0)
