"""#802: a queued animation records its start value when it leaves the queue.

animate(..., conflict_mode='queue') used to record the property's value when animate() was
called; whatever ran in between moved the property, so the queued animation jumped back to
that stale value when it began. Now it starts, as an immediate animation does, from the
value the property has at that moment: behind a plain animation, behind an AnimationChain
step (#800), for a delta, a Color and a bone component.

Every duration and dt is a multiple of 1/16 s, so values compare with ==.
"""
import os
import sys
import tempfile

import mcrfpy

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "unit"))
from _skin_gltf import write_skinned_gltf  # noqa: E402

failures = []


def check(cond, what):
    if not cond:
        failures.append(what)
        print("FAIL:", what)


def equal(got, expected, what):
    check(got == expected, "%s: got %r, expected %r" % (what, got, expected))


scene = mcrfpy.Scene("r802")
mcrfpy.current_scene = scene


def new_frame():
    f = mcrfpy.Frame(pos=(0, 0), size=(10, 10))
    scene.children.append(f)
    return f


def reset_engine():
    for s in mcrfpy.animation_sequences:
        s.stop()
    for a in mcrfpy.animations:
        a.stop()
    mcrfpy.step(0.0625)


# Behind a plain animation: x 0 -> 100; at 50, queue x -> 0.
f = new_frame()
f.animate("x", 100.0, 0.5)
mcrfpy.step(0.25)
f.animate("x", 0.0, 0.5, conflict_mode="queue")
mcrfpy.step(0.25)                       # the first ends at 100; the queued one starts
equal(f.x, 100.0, "the first animation ended")
mcrfpy.step(0.125)
equal(f.x, 75.0, "behind a plain animation: the queued one starts from 100, no jump to 50")

# Behind a chain step (#800 hands the property over at the step's end).
reset_engine()
f = new_frame()
chain = mcrfpy.AnimationChain((f, "x", 100.0, 0.5), mcrfpy.delay(1.0)).start()
mcrfpy.step(0.25)
f.animate("x", 0.0, 0.5, conflict_mode="queue")
mcrfpy.step(0.25)
equal(f.x, 100.0, "the step ended")
mcrfpy.step(0.125)
equal(f.x, 75.0, "behind a chain step: the queued one starts from 100, no jump to 50")
check(chain.running, "the chain runs on")

# A delta is relative to the value when it begins.
reset_engine()
f = new_frame()
f.animate("x", 100.0, 0.5)
mcrfpy.step(0.25)
f.animate("x", 10.0, 0.5, delta=True, conflict_mode="queue")
mcrfpy.step(0.25)
mcrfpy.step(0.5)
equal(f.x, 110.0, "a queued delta adds to the value it began from")

# A Color property.
reset_engine()
f = new_frame()
f.fill_color = (0, 0, 0, 255)
f.animate("fill_color", (200, 0, 0, 255), 0.5)
mcrfpy.step(0.25)
f.animate("fill_color", (0, 0, 0, 255), 0.5, conflict_mode="queue")
mcrfpy.step(0.25)
equal(f.fill_color.r, 200, "the first colour animation ended")
mcrfpy.step(0.25)
equal(f.fill_color.r, 100, "a queued Color starts from the current colour, no jump")

# A bone component: the start is the current pose (rest, then clip, then pose).
reset_engine()
IDENT = (0.0, 0.0, 0.0, 1.0)
tmp = tempfile.mkdtemp(prefix="mcrf802_")
model = mcrfpy.Model3D(write_skinned_gltf(
    os.path.join(tmp, "b.gltf"),
    [("b0", -1, (0, 0, 0), IDENT, (1, 1, 1)), ("b1", 0, (0, 1, 0), IDENT, (1, 1, 1))],
    [((0, 0.5, 0), (0.1, 0.4, 0.1), 0), ((0, 1.5, 0), (0.1, 0.4, 0.1), 1)]))
e = mcrfpy.Entity3D(model=model)
chain = mcrfpy.AnimationChain((e, "bone[b1].translation", (0.0, 3.0, 0.0), 0.5),
                              mcrfpy.delay(1.0)).start()
mcrfpy.step(0.25)                       # (0, 2, 0)
e.animate("bone[b1].translation", (0.0, 1.0, 0.0), 0.5, conflict_mode="queue")
mcrfpy.step(0.25)                       # the step ends at (0, 3, 0): the queued one starts
mcrfpy.step(0.25)
t = e.get_bone_pose("b1")[1]
check(t is not None and all(abs(p - q) < 1e-4 for p, q in zip(t, (0.0, 2.0, 0.0))),
      "a queued bone component starts from the current pose, no jump (%r)" % (t,))
chain.stop()
e2 = mcrfpy.Entity3D(model=model)       # behind a plain animation, from the rest pose
e2.animate("bone[1].translation", (0.0, 2.0, 0.0), 0.5)
mcrfpy.step(0.25)
e2.animate("bone[1].translation", (0.0, 0.0, 0.0), 0.5, conflict_mode="queue")
mcrfpy.step(0.25)
mcrfpy.step(0.25)
t = e2.get_bone_pose(1)[1]
check(t is not None and all(abs(p - q) < 1e-4 for p, q in zip(t, (0.0, 1.0, 0.0))),
      "behind a plain bone animation: starts from (0, 2, 0) (%r)" % (t,))

# A delta end that was valid at animate() but is not from the value the animation starts at:
# dropped, and reported as a ValueError through the callback-error path (#569), never silently.
reset_engine()
e3 = mcrfpy.Entity3D(model=model)
e3.animate("bone[1].scale", (2.0, 2.0, 2.0), 0.5)          # from the rest scale (1, 1, 1)
bad = e3.animate("bone[1].scale", (-2.0, -2.0, -2.0), 0.5, delta=True,
                 conflict_mode="queue")                       # 1 - 2 = -1 at animate(): valid
err = None
try:
    mcrfpy.step(0.5)                                          # starts from 2: 2 - 2 = 0
except ValueError as ex:
    err = ex
check(err is not None, "the invalid recaptured end is reported as a ValueError")
if err is not None:
    text = str(err) + " ".join(getattr(err, "__notes__", []))
    check("bone[1].scale" in text and "0.0" in text and "queued" in text,
          "the report names the property, the end value and the queued animation: %r" % text)
check(bad.is_complete, "the invalid queued animation is dropped")
mcrfpy.step(0.25)
s3 = e3.get_bone_pose(1)[2]
check(s3 is not None and all(abs(v - 2.0) < 1e-4 for v in s3), "the scale stays at 2 (%r)" % (s3,))
equal(len(mcrfpy.animations), 0, "nothing runs")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
