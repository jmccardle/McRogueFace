"""#797: engine-native AnimationChain / AnimationGroup.

Driven with mcrfpy.step(): every duration and dt here is a multiple of 1/16 s, so the
arithmetic is exact and positions can be compared with ==.
"""
import gc
import sys
import weakref

import mcrfpy

failures = []


def check(cond, what):
    if not cond:
        failures.append(what)
        print("FAIL:", what)


def equal(got, expected, what):
    check(got == expected, "%s: got %r, expected %r" % (what, got, expected))


def raises(exc, fn, what, contains=None):
    try:
        fn()
    except exc as e:
        if contains and contains not in str(e) + " ".join(getattr(e, "__notes__", [])):
            failures.append("%s: %r does not mention %r" % (what, e, contains))
            print("FAIL:", failures[-1])
        return e
    except Exception as e:  # noqa: BLE001
        failures.append("%s: raised %r, expected %s" % (what, e, exc.__name__))
        print("FAIL:", failures[-1])
        return None
    failures.append("%s: did not raise %s" % (what, exc.__name__))
    print("FAIL:", failures[-1])
    return None


scene = mcrfpy.Scene("seq")
mcrfpy.current_scene = scene


def new_frame(x=0, y=0):
    f = mcrfpy.Frame(pos=(x, y), size=(10, 10))
    scene.children.append(f)
    return f


def reset_engine():
    for s in mcrfpy.animation_sequences:
        s.stop()
    for a in mcrfpy.animations:
        a.stop()
    mcrfpy.step(0.0625)


# --- step order and frame-exact timing, with leftover carried across steps -----------------
f = new_frame()
log = []
chain = mcrfpy.AnimationChain(
    (f, "x", 100.0, 0.5),
    mcrfpy.delay(0.25),
    lambda: log.append("mid"),
    (f, "y", 100.0, 0.5),
    callback=lambda: log.append("done"),
)
equal(chain.duration, 1.25, "a chain's duration is its steps added up")
check(not chain.running, "a new chain is not running")
equal(chain.start(), chain, "start() returns the chain")
check(chain.running, "a started chain is running")
equal(f.x, 0.0, "the first step starts where the property is")
mcrfpy.step(0.125)
equal(f.x, 25.0, "x after 0.125 s")
mcrfpy.step(0.25)
equal(f.x, 75.0, "x after 0.375 s")
mcrfpy.step(0.25)          # t = 0.625: x done at 0.5, 0.125 s into the delay
equal((f.x, f.y), (100.0, 0.0), "x lands on its end value, y has not started")
equal(log, [], "the callable step has not run during the delay")
mcrfpy.step(0.25)          # t = 0.875: delay ended at 0.75, callable, then 0.125 s of y
equal(log, ["mid"], "the callable step ran when the delay ended")
equal(f.y, 25.0, "the leftover 0.125 s went into the next step")
mcrfpy.step(0.375)         # t = 1.25: the end
equal(f.y, 100.0, "y at the end")
equal(log, ["mid", "done"], "the callback runs once, at the end")
check(not chain.running, "the finished chain is not running")
equal(mcrfpy.animation_sequences, (), "a finished chain is no longer held by the engine")
mcrfpy.step(0.5)
equal(log, ["mid", "done"], "nothing runs after the end")

# --- a loop never drifts ----------------------------------------------------------------------
reset_engine()
f = new_frame()
loop = mcrfpy.AnimationChain((f, "x", 100.0, 0.25), (f, "x", 0.0, 0.25), loop=True).start()
t = 0.0
dt = 0.1875   # 3/16 s: never lines up with the 0.25 s steps
drift = []
for i in range(800):  # 150 s: 300 passes
    mcrfpy.step(dt)
    t += dt
    phase = t % 0.5
    expected = phase / 0.25 * 100.0 if phase < 0.25 else (0.5 - phase) / 0.25 * 100.0
    if f.x != expected:
        drift.append((i, f.x, expected))
equal(drift[:3], [], "a looping chain stays on the clock")
check(loop.running, "a loop is still running after 300 passes")
loop.stop()
check(not loop.running, "stop() stops a loop")
x = f.x
mcrfpy.step(0.25)
equal(f.x, x, "a stopped chain leaves the property where it was")

# A dt that is not a binary fraction (1/60 s): within float noise after 10 s.
f = new_frame()
loop = mcrfpy.AnimationChain((f, "x", 100.0, 0.25), (f, "x", 0.0, 0.25), loop=True).start()
for i in range(600):
    mcrfpy.step(1.0 / 60.0)
check(abs(f.x - 0.0) < 0.05, "after 10 s of 1/60 s frames the loop is back at 0 (x=%r)" % f.x)
loop.stop()

# --- a group ends with its longest member -------------------------------------------------------
reset_engine()
f = new_frame()
log = []
group = mcrfpy.AnimationGroup(
    (f, "x", 100.0, 0.5),
    (f, "y", 100.0, 1.0),
    mcrfpy.delay(0.75),
    callback=lambda: log.append("group"),
)
equal(group.duration, 1.0, "a group's duration is its longest step")
group.start()
mcrfpy.step(0.5)
equal((f.x, f.y), (100.0, 50.0), "group members run together")
equal(log, [], "the group has not ended with its shortest member")
mcrfpy.step(0.4375)
equal(log, [], "nor with its delay")
mcrfpy.step(0.0625)
equal((f.y, log), (100.0, ["group"]), "the group ends with its longest member")

# --- nesting: leftover carries out of a group into the next step of the chain ------------------
reset_engine()
a, b = new_frame(), new_frame()
log = []
inner = mcrfpy.AnimationChain((b, "y", 50.0, 0.25), (b, "y", 0.0, 0.25),
                              callback=lambda: log.append("inner"))
outer = mcrfpy.AnimationChain(
    mcrfpy.AnimationGroup((a, "x", 100.0, 0.5), inner),
    (a, "y", 100.0, 0.5),
    callback=lambda: log.append("outer"),
)
equal(outer.duration, 1.0, "nested durations add up")
raises(RuntimeError, inner.start, "a nested chain cannot be started on its own",
       contains="outermost")
raises(RuntimeError, inner.stop, "a nested chain cannot be stopped on its own")
outer.start()
check(inner.running, "a nested chain in the first group is running")
mcrfpy.step(0.375)
equal((a.x, b.y), (75.0, 25.0), "nested chain inside a group")
mcrfpy.step(0.25)          # t = 0.625: group ended at 0.5, 0.125 s into a.y
equal(log, ["inner"], "the nested chain's own callback runs when it ends")
check(not inner.running, "a finished nested chain is not running")
equal(a.y, 25.0, "leftover carried out of the group")
mcrfpy.step(0.375)
equal((a.y, log), (100.0, ["inner", "outer"]), "the outer chain ends")
raises(ValueError, lambda: mcrfpy.AnimationChain(inner), "a chain can be a step of one sequence only",
       contains="already a step")

# --- claims ---------------------------------------------------------------------------------------
reset_engine()
f = new_frame()
log = []
chain = mcrfpy.AnimationChain((f, "x", 100.0, 1.0), (f, "y", 100.0, 1.0),
                              callback=lambda: log.append("claimed"))
chain.start()
mcrfpy.step(0.25)
f.animate("y", 50.0, 0.5)   # y: the chain's step on it has not begun, so nothing holds it (#800)
check(chain.running, "animate() on a property a later step uses leaves the chain running")
mcrfpy.step(0.75)
equal((f.x, f.y), (100.0, 50.0), "the chain moved x while the new animation moved y")
mcrfpy.step(1.0)
equal(f.y, 100.0, "the chain's y step took y when it began")
equal(log, ["claimed"], "the chain ended and called back")

# A newer sequence whose step takes a property cancels only the older one's step on it (#800;
# tests/regression/issue_800_per_step_claims_test.py has the timeline).
reset_engine()
f = new_frame()
old = mcrfpy.AnimationChain((f, "opacity", 0.5, 1.0), (f, "x", 100.0, 1.0)).start()
new = mcrfpy.AnimationGroup((f, "opacity", 0.0, 1.0)).start()
check(old.running and new.running, "a later sequence taking one property leaves the older running")
equal(mcrfpy.animation_sequences, (old, new), "both are held")

# start() replaces a running animation on a claimed property (completing it, as animate() does).
reset_engine()
f = new_frame()
f.animate("x", 40.0, 1.0)
chain = mcrfpy.AnimationChain((f, "x", 100.0, 0.5)).start()
equal(len(mcrfpy.animations), 0, "the chain's start() replaced the running animation")
equal(f.x, 40.0, "the replaced animation jumped to its end, as with animate()'s default")
mcrfpy.step(0.25)
equal(f.x, 70.0, "the chain's step started from there")

# conflict_mode='error' refuses, 'queue' waits for the chain.
raises(RuntimeError, lambda: f.animate("x", 0.0, 0.5, conflict_mode="error"),
       "conflict_mode='error' on a claimed property", contains="AnimationChain")
check(chain.running, "the refused animation did not stop the chain")
f.animate("x", 0.0, 0.25, conflict_mode="queue")
check(chain.running, "a queued animation does not stop the chain")
mcrfpy.step(0.25)          # the chain ends
check(not chain.running, "the chain ended")
mcrfpy.step(0.0625)        # the queued animation starts
mcrfpy.step(0.25)
equal(f.x, 0.0, "the queued animation ran after the chain")

# --- fire and forget ---------------------------------------------------------------------------
reset_engine()
f = new_frame()
log = []
mcrfpy.AnimationChain((f, "x", 100.0, 0.5), callback=lambda: log.append("forgotten")).start()
gc.collect()
equal(len(mcrfpy.animation_sequences), 1, "the engine holds a chain nobody refers to")
held = mcrfpy.animation_sequences[0]
check(held is mcrfpy.animation_sequences[0], "the held chain keeps its identity")
del held
gc.collect()
mcrfpy.step(0.5)
equal((f.x, log), (100.0, ["forgotten"]), "an unreferenced chain runs to its end")


class Breathe(mcrfpy.AnimationChain):
    pass


b = Breathe((f, "w", 20.0, 0.25), (f, "w", 10.0, 0.25), loop=True)
wr = weakref.ref(b)
b.start()
del b
gc.collect()
check(wr() is not None and wr() is mcrfpy.animation_sequences[0],
      "a running subclass instance is kept, and listed as itself")
mcrfpy.animation_sequences[0].stop()
gc.collect()
check(wr() is None, "a stopped, unreferenced chain is freed")

# A cycle through a stopped chain's callback is collectable (#468).
f2 = new_frame()
holder = {}
c = mcrfpy.AnimationChain((f2, "x", 1.0, 0.25), callback=lambda: holder)
holder["chain"] = c
wr = weakref.ref(c)
del c, holder
gc.collect()
check(wr() is None, "a chain in a cycle through its own callback is collected")

# --- restart, complete, a gone target --------------------------------------------------------
reset_engine()
f = new_frame()
log = []
chain = mcrfpy.AnimationChain((f, "x", 100.0, 0.5), lambda: log.append("step"),
                              (f, "x", 0.0, 0.5), callback=lambda: log.append("end"))
chain.start()
mcrfpy.step(0.25)
chain.start()              # again, while running: from the top, no callback for the old run
equal(log, [], "a restart does not call back")
mcrfpy.step(0.25)
equal(f.x, 75.0, "the restarted chain's first step starts from where x is (50 -> 100)")
chain.complete()
equal((f.x, log), (0.0, ["step", "end"]), "complete() runs the rest at once, then calls back")
check(not chain.running, "a completed chain is not running")
chain.complete()           # not running: nothing
equal(log, ["step", "end"], "complete() of a chain that is not running does nothing")

loop = mcrfpy.AnimationChain((f, "x", 10.0, 0.25), (f, "x", 20.0, 0.25), loop=True,
                             callback=lambda: log.append("loop end")).start()
loop.complete()
equal((f.x, log[-1]), (20.0, "loop end"), "complete() ends a loop at the end of its pass")

g = new_frame()
log = []
chain = mcrfpy.AnimationChain((g, "x", 100.0, 0.5), callback=lambda: log.append("gone")).start()
mcrfpy.step(0.125)
scene.children.remove(g)
del g
gc.collect()
mcrfpy.step(0.125)
check(not chain.running, "a chain whose target is gone stops")
equal(log, [], "and does not call back, as a plain animation does not")

# Zero-time steps at the front run at start(), not a frame later.
f = new_frame(x=5)
log = []
mcrfpy.AnimationChain(lambda: log.append("now"), (f, "x", 0.0, 0.0), (f, "opacity", 0.0, 0.5)).start()
equal((log, f.x), (["now"], 0.0), "zero-time steps run at start()")

# --- construction validates every step ------------------------------------------------------------
reset_engine()
f = new_frame()
raises(ValueError, lambda: mcrfpy.AnimationChain(), "a chain needs a step", contains="at least one")
raises(ValueError, lambda: mcrfpy.AnimationChain((f, "x", 1.0, 0.25), (f, "nope", 1.0, 0.25)),
       "an unknown property raises at construction", contains="step 2")
raises(TypeError, lambda: mcrfpy.AnimationGroup((f, "x", "far", 0.25)),
       "a wrong value type raises at construction")
raises(ValueError, lambda: mcrfpy.AnimationGroup((f, "x", 1.0, -1.0)), "a negative duration")
raises(TypeError, lambda: mcrfpy.AnimationChain((f, "x", 1.0)), "a 3-tuple step")
raises(TypeError, lambda: mcrfpy.AnimationChain([f, "x", 1.0, 0.25]), "a list step")
raises(TypeError, lambda: mcrfpy.AnimationChain((mcrfpy.Color(1, 2, 3), "r", 1, 0.25)),
       "a target without animate()")
raises(ValueError, lambda: mcrfpy.AnimationChain(lambda: None, mcrfpy.delay(0), loop=True),
       "a loop that takes no time", contains="take time")
raises(ValueError, lambda: mcrfpy.delay(-1), "a negative delay")
raises(ValueError, lambda: mcrfpy.delay(float("inf")), "an infinite delay")
raises(TypeError, lambda: mcrfpy.AnimationChain(mcrfpy.delay(1), speed=2), "an unknown keyword")
raises(TypeError, lambda: mcrfpy.AnimationChain(mcrfpy.delay(1), callback=5), "a callback that is not callable")
raises(TypeError, lambda: type(mcrfpy.delay(1))(), "Delay is not instantiable")
twice = mcrfpy.AnimationChain(mcrfpy.delay(0.25))
raises(ValueError, lambda: mcrfpy.AnimationGroup(twice, twice), "the same chain twice")
check(mcrfpy.AnimationGroup(twice) is not None, "after a refused parent the chain is free again")
equal(f.x, 0.0, "building a chain changes nothing on the target")
equal(len(mcrfpy.animations), 0, "building a chain starts no animation")

# A step uses the engine's animate(), not a Python override of it.
class Loud(mcrfpy.Frame):
    def animate(self, *args, **kwargs):
        raise AssertionError("a step called the Python override")


loud = Loud(pos=(0, 0), size=(5, 5))
scene.children.append(loud)
mcrfpy.AnimationChain((loud, "x", 50.0, 0.25)).start()
mcrfpy.step(0.25)
equal(loud.x, 50.0, "a subclass with its own animate() is animated by the engine's")

# Easing, as animate() takes it.
reset_engine()
f = new_frame()
mcrfpy.AnimationChain((f, "x", 100.0, 1.0, mcrfpy.Easing.EASE_IN)).start()
mcrfpy.step(0.5)
equal(f.x, 25.0, "a step's easing is applied")

# Every target animate() takes: Entity (in a grid) and Entity3D.
reset_engine()
grid = mcrfpy.Grid(grid_size=(10, 10), pos=(0, 0), size=(160, 160), texture=mcrfpy.default_texture)
scene.children.append(grid)
e = mcrfpy.Entity(grid_pos=(0, 0), grid=grid)
mcrfpy.AnimationChain((e, "draw_pos", (4.0, 0.0), 0.5), (e, "draw_pos", (4.0, 2.0), 0.5)).start()
mcrfpy.step(0.75)
equal((e.draw_pos.x, e.draw_pos.y), (4.0, 1.0), "an Entity in a chain")
e3 = mcrfpy.Entity3D()
mcrfpy.AnimationGroup((e3, "world_x", 2.0, 0.5), (e3, "rotation", 90.0, 0.5)).start()
mcrfpy.step(0.25)
equal((e3.world_x, e3.rotation), (1.0, 45.0), "an Entity3D in a group")

# --- errors in steps and callbacks --------------------------------------------------------------
reset_engine()
f = new_frame()


def boom():
    raise KeyError("boom")


e = raises(KeyError, lambda: mcrfpy.AnimationChain(boom, (f, "x", 1.0, 0.25)).start(),
           "a callable step raising during start() propagates")
equal(mcrfpy.animation_sequences, (), "and the chain is stopped")

chain = mcrfpy.AnimationChain((f, "x", 1.0, 0.25), boom, (f, "y", 1.0, 0.25)).start()
e = raises(KeyError, lambda: mcrfpy.step(0.5), "a step raising in a frame is re-raised by step() (#569)")
check(e is not None and any("AnimationChain step" in n for n in getattr(e, "__notes__", [])),
      "the re-raised error names the AnimationChain step")
check(not chain.running, "a chain whose step raised is stopped")
equal(f.y, 0.0, "no step after the one that raised ran")

chain = mcrfpy.AnimationGroup((f, "x", 2.0, 0.25), callback=boom).start()
e = raises(KeyError, lambda: mcrfpy.step(0.5), "a raising callback is re-raised by step() (#569)")
check(e is not None and any("AnimationGroup" in n for n in getattr(e, "__notes__", [])),
      "the re-raised error names the AnimationGroup")

# A running chain at exit is released by the teardown (#468): leave one running.
f = new_frame()
mcrfpy.AnimationChain((f, "x", 100.0, 0.5), (f, "x", 0.0, 0.5), loop=True,
                      callback=lambda: f).start()

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
