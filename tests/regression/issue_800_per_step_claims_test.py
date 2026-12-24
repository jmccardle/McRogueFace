"""#800: AnimationChain / AnimationGroup claim a (target, property) per step.

A sequence holds a property only while one of its own steps is animating it. Another claim
on it (animate(), a bone pose write, the sequence's own callable) cancels only that step:
the sequence keeps its timeline and the rest of it runs. QUEUE waits for the step, ERROR
raises only while a step holds the property.

Every duration and dt is a multiple of 1/16 s, so values compare with ==.
"""
import math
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


scene = mcrfpy.Scene("r800")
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


# --- the idle loop: head step, delay, tail step, head step, loop (x = head, y = tail) ------------
f = new_frame()
idle = mcrfpy.AnimationChain((f, "x", 16.0, 0.5), mcrfpy.delay(0.5), (f, "y", 16.0, 0.5),
                             (f, "x", 0.0, 0.5), loop=True).start()
mcrfpy.step(0.5)
equal(f.x, 16.0, "idle: the head step ran")
mcrfpy.step(0.25)                       # in the delay: the chain holds nothing
f.animate("x", 32.0, 0.25)
check(idle.running, "idle: an outside head animate during the delay leaves the chain running")
mcrfpy.step(0.25)
equal(f.x, 32.0, "idle: the outside head animation ran")
mcrfpy.step(0.25)
check(idle.running and f.y == 8.0, "idle: the tail is moving (y=%r)" % f.y)
mcrfpy.step(0.25)                       # the tail ends; the second head step takes x from 32
mcrfpy.step(0.25)
equal(f.x, 16.0, "idle: the next head step starts from where the outside animation left x")

# ... and an outside head animate DURING a head step cancels only that step.
reset_engine()
f = new_frame()
log = []
chain = mcrfpy.AnimationChain((f, "x", 16.0, 0.5), mcrfpy.delay(0.5), (f, "y", 16.0, 0.5),
                              callback=lambda: log.append("done"))
chain.start()
mcrfpy.step(0.25)
equal(f.x, 8.0, "head step half way")
f.animate("x", 100.0, 1.0)              # replaces the head step
check(chain.running, "an outside animate during a step leaves the chain running")
mcrfpy.step(0.25)                       # the cancelled step's slot ends: it writes nothing
equal(f.x, 31.0, "the cancelled step no longer writes x (8 + 92/4)")
mcrfpy.step(0.5)                        # the delay
equal(f.y, 0.0, "the tail has not started before its time")
mcrfpy.step(0.25)
equal(f.y, 8.0, "the tail starts on time")
mcrfpy.step(0.25)
check(f.y == 16.0 and not chain.running, "the chain reaches its end")
equal(log, ["done"], "a chain whose step was cancelled still calls back at its end")

# --- conflict_mode='error' raises only while a step holds the property -------------------------
reset_engine()
f = new_frame()
chain = mcrfpy.AnimationChain((f, "x", 16.0, 0.5), mcrfpy.delay(0.5)).start()
mcrfpy.step(0.25)
try:
    f.animate("x", 0.0, 0.25, conflict_mode="error")
    check(False, "'error' during a step raises")
except RuntimeError as e:
    check("AnimationChain" in str(e), "'error' during a step names the chain: %s" % e)
check(chain.running, "the refused animation left the chain running")
mcrfpy.step(0.5)                        # into the delay
f.animate("x", 0.0, 0.25, conflict_mode="error")   # free between steps: no raise
check(chain.running, "'error' between steps does not raise and the chain runs on")

# --- QUEUE waits for the step, not the (looping) sequence ---------------------------------------
reset_engine()
f = new_frame()
loop = mcrfpy.AnimationChain((f, "x", 16.0, 0.5), mcrfpy.delay(1.0), loop=True).start()
mcrfpy.step(0.25)
f.animate("x", 100.0, 0.25, conflict_mode="queue")
equal(len(mcrfpy.animations), 0, "the queued animation waits while the step holds x")
mcrfpy.step(0.25)                       # the step ends: x is free, the queued animation starts
equal(f.x, 16.0, "the step ran to its end")
mcrfpy.step(0.25)
equal(f.x, 100.0, "the queued animation ran after the step, behind a looping chain")
check(loop.running, "the loop runs on")
mcrfpy.step(0.75)                       # the delay ends at 1.5: the next pass retakes x
mcrfpy.step(0.25)
equal(f.x, 58.0, "the next pass retook x from where the queued animation left it")
mcrfpy.step(0.25)
mcrfpy.step(1.0)
equal(f.x, 16.0, "the queued animation ran once")

# --- QUEUE against back-to-back steps of a loop: next in line, the next step yields -------------
reset_engine()
f = new_frame()
loop = mcrfpy.AnimationChain((f, "x", 100.0, 0.5), (f, "x", 0.0, 0.5), loop=True).start()
mcrfpy.step(0.25)                       # x at 50
queued = f.animate("x", 20.0, 0.5, conflict_mode="queue")
mcrfpy.step(0.25)                       # step 1 ends (x 100): the queued animation takes x
check(loop.running and f.x == 100.0, "step 1 ran to its end, the loop runs (x=%r)" % f.x)
equal(len(mcrfpy.animations), 1, "the queued animation runs at the first step boundary")
mcrfpy.step(0.25)
equal(f.x, 60.0, "the queued animation runs from 100, no jump (#802); step 2 yielded")
mcrfpy.step(0.25)                       # step 2's slot ends (cancelled: writes nothing)
equal(f.x, 20.0, "the queued animation ended; the yielded step 2 wrote nothing at its end")
mcrfpy.step(0.25)
check(loop.running and f.x == 60.0, "the next pass retakes x (x=%r)" % f.x)
mcrfpy.step(0.25)                       # step 1 ends; step 2 takes x normally
mcrfpy.step(0.25)
equal(f.x, 50.0, "step 2 runs on the second pass: the queued animation ran once")
equal(len(mcrfpy.animations), 0, "nothing is queued any more")

# --- only the FIRST step to begin at a handover gives way, whatever the frame size -------------
for how in ("small", "big", "complete"):
    reset_engine()
    f = new_frame()
    chain = mcrfpy.AnimationChain((f, "x", 10.0, 0.5), (f, "x", 20.0, 0.5), (f, "x", 30.0, 0.5))
    chain.start()
    mcrfpy.step(0.25)
    f.animate("x", 5.0, 0.25, conflict_mode="queue")
    if how == "small":
        mcrfpy.step(0.25)               # step 1 ends at 10; the queued one takes x; step 2 yields
        mcrfpy.step(0.25)
        equal(f.x, 5.0, "small steps: the queued animation ran, step 2 gave way")
        mcrfpy.step(0.25)               # step 2's slot ends: it wrote nothing
        equal(f.x, 5.0, "small steps: step 2 wrote nothing")
        for _ in range(4):
            mcrfpy.step(0.125)
    elif how == "big":
        mcrfpy.step(2.6)
    else:
        chain.complete()
    check(not chain.running, "%s: the chain ended" % how)
    equal(f.x, 30.0, "%s: step 3 wrote x" % how)

# --- a callable animates x, the next step takes x in the same instant (#800 isStopped checks) ---
reset_engine()
f = new_frame()
chain = mcrfpy.AnimationChain((f, "y", 16.0, 0.25), lambda: f.animate("x", 64.0, 1.0),
                              (f, "x", 32.0, 0.25), mcrfpy.delay(1.0)).start()
mcrfpy.step(0.25)                       # the callable's animation is replaced at once
equal(len(mcrfpy.animations), 0, "the replaced animation is not listed")
mcrfpy.step(0.25)                       # the x step ends: x is free
equal(f.x, 32.0, "the step took x")
equal(len(mcrfpy.animations), 0, "the replaced animation never started after the step")
f.animate("x", 0.0, 0.25, conflict_mode="error")   # must not raise: nothing holds x
check(chain.running, "the chain runs on")

# --- a group refuses two members (nested chains included) on one property, and says why -------
try:
    mcrfpy.AnimationGroup(mcrfpy.AnimationChain((f, "x", 1.0, 0.5)),
                          mcrfpy.AnimationChain(mcrfpy.delay(1.0), (f, "x", 2.0, 0.5)))
    check(False, "a group with x in two nested chains is refused")
except ValueError as e:
    check("same time" in str(e) and "cancel each other" in str(e), "the refusal says why: %s" % e)

# --- the chain's own callable animating a property a later step uses ---------------------------
reset_engine()
f = new_frame()
log = []
chain = mcrfpy.AnimationChain((f, "y", 16.0, 0.25), lambda: f.animate("x", 64.0, 0.5),
                              mcrfpy.delay(0.25), (f, "x", 0.0, 0.5),
                              callback=lambda: log.append("done"))
chain.start()
mcrfpy.step(0.25)                       # the callable starts x moving
check(chain.running, "the chain's own callable animating x leaves it running")
mcrfpy.step(0.25)                       # x at 32; the x step begins and replaces the animation
equal(f.x, 32.0, "the callable's animation ran until the x step")
mcrfpy.step(0.25)
equal(f.x, 16.0, "the x step took x from there")
mcrfpy.step(0.25)
check(f.x == 0.0 and log == ["done"], "the chain ended normally (x=%r, log=%r)" % (f.x, log))

# --- a group where one member is overridden: the others finish, the duration is unchanged -----
reset_engine()
f = new_frame()
log = []
group = mcrfpy.AnimationGroup((f, "x", 16.0, 1.0), (f, "y", 16.0, 0.5),
                              callback=lambda: log.append("done"))
group.start()
mcrfpy.step(0.25)
f.animate("x", 100.0, 0.25)             # the longest member is cancelled
mcrfpy.step(0.25)
check(group.running and f.y == 16.0, "the other member finished (y=%r)" % f.y)
equal(f.x, 100.0, "the overriding animation owns x")
mcrfpy.step(0.25)
check(group.running and log == [], "the group runs on for the cancelled member's slot")
mcrfpy.step(0.25)
check(not group.running and log == ["done"], "the group ends at its full duration")
equal(f.x, 100.0, "the cancelled member wrote nothing at its end")

# --- a newer chain's step cancels only the older chain's step on that property ----------------
reset_engine()
f = new_frame()
old = mcrfpy.AnimationChain((f, "opacity", 0.5, 1.0), (f, "x", 16.0, 1.0)).start()
new = mcrfpy.AnimationGroup((f, "opacity", 0.0, 0.5)).start()
check(old.running and new.running, "a newer sequence taking one property leaves the older running")
mcrfpy.step(0.5)
check(f.opacity == 0.0 and not new.running, "the newer one ran to its end")
mcrfpy.step(0.5)
equal(f.opacity, 0.0, "the older one's cancelled step wrote nothing at its end")
mcrfpy.step(0.5)
equal(f.x, 8.0, "the older one's next step runs on time")
equal(mcrfpy.animation_sequences, (old,), "only the older one is held now")

# --- bones: a pose write during a step; a looping chain retakes the bone on its next pass -----
reset_engine()
IDENT = (0.0, 0.0, 0.0, 1.0)


def zrot(deg):
    h = math.radians(deg) / 2
    return (0.0, 0.0, math.sin(h), math.cos(h))


def close(a, b, eps=1e-4):
    return a is not None and all(abs(p - q) < eps for p, q in zip(a, b))


tmp = tempfile.mkdtemp(prefix="mcrf800_")
model = mcrfpy.Model3D(write_skinned_gltf(
    os.path.join(tmp, "b.gltf"),
    [("b0", -1, (0, 0, 0), IDENT, (1, 1, 1)), ("b1", 0, (0, 1, 0), IDENT, (1, 1, 1))],
    [((0, 0.5, 0), (0.1, 0.4, 0.1), 0), ((0, 1.5, 0), (0.1, 0.4, 0.1), 1)]))
e = mcrfpy.Entity3D(model=model)
loop = mcrfpy.AnimationChain((e, "bone[b1].rotation", zrot(90), 0.5),
                             (e, "bone[b1].rotation", zrot(0), 0.5),
                             mcrfpy.delay(0.5), loop=True).start()
mcrfpy.step(0.25)
e.set_bone_pose("b1", rotation=zrot(10))     # during the first step: only it is cancelled
check(loop.running, "a pose write during a bone step leaves the chain running")
mcrfpy.step(0.25)
check(close(e.get_bone_pose("b1")[0], zrot(10)), "the cancelled step wrote nothing at its end")
mcrfpy.step(0.25)
check(close(e.get_bone_pose("b1")[0], zrot(5)),
      "the next step on the bone starts from the pose (%r)" % (e.get_bone_pose("b1")[0],))
mcrfpy.step(0.25)
mcrfpy.step(0.25)                            # in the delay: the bone is free
e.set_bone_pose("b1", rotation=zrot(40))
check(loop.running, "a pose write between steps leaves the loop running")
mcrfpy.step(0.25)                            # the next pass begins and retakes the bone
mcrfpy.step(0.25)
check(close(e.get_bone_pose("b1")[0], zrot(65)),
      "the next pass retakes the bone (%r)" % (e.get_bone_pose("b1")[0],))
loop.stop()

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
