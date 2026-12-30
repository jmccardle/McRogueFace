"""#803: a zero-duration animation writes and calls back when it starts, not at animate().

The start functions used to write a zero-duration animation's value and run its callback
before the AnimationManager had looked at conflict_mode. So one queued behind a running
animation wrote at once, was overwritten, and never wrote again; one refused by
conflict_mode='error' had already written; and one that replaced a running animation was
overwritten by that animation's end value.

Now it starts where any other animation does: at once when the property is free (pinned by
tests/unit/animation_instant_test.py), else when it leaves the queue. A queued animation
starts at the end of the update in which the one ahead of it ended, with none of that frame's
leftover time; an instant one also ends there, so the next in the queue starts in that same
update: it uses up no frame.

Every duration and dt is a multiple of 1/16 s, so values compare with ==.
"""
import io
import gc
import os
import sys
import tempfile

import mcrfpy

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "unit"))
from _skin_gltf import write_skinned_gltf  # noqa: E402

failures = []


def equal(got, expected, what):
    if got != expected:
        failures.append(what)
        print("FAIL: %s: got %r, expected %r" % (what, got, expected))


def raises(exc, fn, what):
    try:
        fn()
    except exc as e:
        return e
    failures.append(what)
    print("FAIL: %s: no %s" % (what, exc.__name__))


scene = mcrfpy.Scene("r803")
mcrfpy.current_scene = scene


def new_frame():
    for s in mcrfpy.animation_sequences:
        s.stop()
    for a in mcrfpy.animations:
        a.stop()
    mcrfpy.step(0.0625)
    f = mcrfpy.Frame(pos=(0, 0), size=(10, 10))
    scene.children.append(f)
    return f


def listed():
    return [(a.property, a.is_complete) for a in mcrfpy.animations]


# ---- the issue: queued behind a running animation, for every kind of target ----
IDENT = (0.0, 0.0, 0.0, 1.0)
tmp = tempfile.mkdtemp(prefix="mcrf803_")
model = mcrfpy.Model3D(write_skinned_gltf(
    os.path.join(tmp, "b.gltf"),
    [("b0", -1, (0, 0, 0), IDENT, (1, 1, 1)), ("b1", 0, (0, 1, 0), IDENT, (1, 1, 1))],
    [((0, 0.5, 0), (0.1, 0.4, 0.1), 0), ((0, 1.5, 0), (0.1, 0.4, 0.1), 1)]))
grid = mcrfpy.Grid(grid_size=(4, 4), pos=(0, 0), size=(64, 64), texture=mcrfpy.default_texture)
scene.children.append(grid)
entity = mcrfpy.Entity((0, 0), grid=grid)
entity.sprite_index = 0
layer = mcrfpy.ColorLayer(name="fog", z_index=1)
grid.add_layer(layer)
caption = mcrfpy.Caption(text="", pos=(0, 0))
scene.children.append(caption)
e3 = mcrfpy.Entity3D(model=model)


def xy(v):
    return (v.x, v.y)


fr = new_frame()
KINDS = [  # what, target, property, the running one's end, the instant's value, read back
    ("Frame.x", fr, "x", 8.0, 3.0, lambda: fr.x),
    ("Frame.fill_color", fr, "fill_color", (8, 8, 8, 255), (1, 2, 3, 4),
     lambda: tuple(getattr(fr.fill_color, c) for c in "rgba")),
    ("Caption.text", caption, "text", "abcd", "z", lambda: caption.text),
    ("Entity.draw_pos", entity, "draw_pos", (2.0, 2.0), (3.0, 1.0), lambda: xy(entity.draw_pos)),
    ("Entity.sprite_index", entity, "sprite_index", 8, 5, lambda: entity.sprite_index),
    ("Entity3D.world_x", e3, "world_x", 8.0, 3.0, lambda: e3.world_pos[0]),
    ("Entity3D bone", e3, "bone[1].translation", (0.0, 5.0, 0.0), (0.0, 2.0, 0.0),
     lambda: tuple(e3.get_bone_pose(1)[1])),
    ("ColorLayer.offset", layer, "offset", (2.0, 2.0), (1.0, 3.0), lambda: xy(layer.offset)),
]
for what, target, prop, end, value, read in KINDS:
    log = []
    target.animate(prop, end, 0.5, callback=lambda *a: log.append(("first", read())))
    mcrfpy.step(0.25)
    middle = read()
    q = target.animate(prop, value, 0, conflict_mode="queue",
                       callback=lambda t, p, v: log.append(("instant", t is target, read())))
    equal(read(), middle, what + ": queued, it writes nothing at animate()")
    equal((log, q.is_complete, len(mcrfpy.animations)), ([], False, 1),
          what + ": queued, no callback, not complete, not listed")
    mcrfpy.step(0.125)
    equal(log, [], what + ": still waiting")
    mcrfpy.step(0.125)
    equal(log, [("first", end), ("instant", True, value)],
          what + ": the running one ends, then the instant one writes and calls back")
    equal((read(), q.is_complete), (value, True), what + ": its value stays")
    equal([a.is_complete for a in mcrfpy.animations], [True],
          what + ": listed until the next update, as an immediate one is")
    mcrfpy.step(0.25)
    equal((read(), len(log), listed()), (value, 2, []), what + ": once only")

# ---- several in a row, mixed with ones that take time ----
f = new_frame()
order = []


def note(name):
    return lambda t, p, v: order.append((name, v))


f.animate("x", 16.0, 0.25, callback=note("a"))
for name, value, dur in (("i1", 100.0, 0), ("i2", 200.0, 0), ("b", 0.0, 0.5),
                         ("i3", 300.0, 0), ("i4", 400.0, 0)):
    f.animate("x", value, dur, conflict_mode="queue", callback=note(name))
mcrfpy.step(0.1875 + 0.125)     # 'a' ends 0.0625 before the end of this frame
equal(order, [("a", 16.0), ("i1", 100.0), ("i2", 200.0)], "instants in a row run in one frame")
equal(f.x, 200.0, "the leftover 0.0625 s is not carried into 'b': it starts at the frame's end")
mcrfpy.step(0.25)
equal(f.x, 100.0, "'b' took over in the same frame, from the last instant's value")
mcrfpy.step(0.25)
equal(order[3:], [("b", 0.0), ("i3", 300.0), ("i4", 400.0)], "the instants behind 'b'")
equal(f.x, 400.0, "the last one stands")

# A delta is relative to the value when its turn comes; ping-pong ends where it began (#802).
f = new_frame()
f.animate("x", 16.0, 0.25)
f.animate("x", 4.0, 0, delta=True, conflict_mode="queue")
f.animate("x", 99.0, 0, mcrfpy.Easing.PING_PONG, conflict_mode="queue")
f.animate("x", 4.0, 0, delta=True, conflict_mode="queue")
mcrfpy.step(0.25)
equal(f.x, 24.0, "queued deltas add up from the value each began at")

# A looping instant takes its turn and holds the property.
f = new_frame()
f.animate("x", 16.0, 0.25)
hog = f.animate("x", 5.0, 0, loop=True, conflict_mode="queue")
f.animate("x", 1.0, 0, conflict_mode="queue")
mcrfpy.step(0.25)
mcrfpy.step(0.25)
equal((f.x, hog.is_complete), (5.0, False), "a queued looping instant holds the property")
hog.stop()
mcrfpy.step(0.25)
equal(f.x, 1.0, "stopped, the next in the queue goes")

# ---- the other conflict modes ----
f = new_frame()
calls = []
old = f.animate("x", 100.0, 1.0, callback=note("replaced"))
mcrfpy.step(0.25)
f.animate("x", 0.0, 0, callback=lambda *a: calls.append(f.x))
equal((f.x, calls), (0.0, [0.0]), "replacing a running animation: the new value stands")
mcrfpy.step(0.25)
equal((f.x, listed()), (0.0, []), "and still does a frame later")

f = new_frame()
f.animate("x", 100.0, 1.0)
raises(RuntimeError, lambda: f.animate("x", 7.0, 0, conflict_mode="error",
                                       callback=lambda *a: calls.append("error")),
       "conflict_mode='error' on a busy property")
equal((f.x, calls), (0.0, [0.0]), "refused: no value written, no callback")

# ---- the same, asked for from a callback inside the update ----
for mode, during, after in (("queue", 0.0, 7.0), ("replace", 7.0, 7.0), ("error", 0.0, 8.0)):
    f = new_frame()
    seen = []

    def ask(*args):
        # f.x is animated after f.y, so it is still 0 here
        try:
            f.animate("x", 7.0, 0, conflict_mode=mode, callback=lambda *a: seen.append("cb"))
        except RuntimeError:
            seen.append("refused")
        seen.append(f.x)

    f.animate("y", 1.0, 0.25, callback=ask)
    f.animate("x", 8.0, 0.25)
    mcrfpy.step(0.25)
    equal(seen, {"queue": [during, "cb"], "replace": ["cb", during],
                 "error": ["refused", during]}[mode], "in the update, %s: the order" % mode)
    equal(f.x, after, "in the update, %s: the value" % mode)
    mcrfpy.step(0.25)
    equal((f.x, listed()), (after, []), "in the update, %s: a frame later" % mode)

# ---- a callback that starts another animation ----
f = new_frame()
f.animate("x", 16.0, 0.25)
f.animate("x", 0.0, 0, conflict_mode="queue",
          callback=lambda *a: f.animate("x", 8.0, 0.5))
f.animate("x", 50.0, 0, conflict_mode="queue")
mcrfpy.step(0.25)
equal(f.x, 0.0, "the instant one ran; its callback's animation took the property")
mcrfpy.step(0.25)
equal(f.x, 4.0, "the callback's animation runs, the next in the queue waits for it")
mcrfpy.step(0.25)
equal(f.x, 50.0, "then the next in the queue goes")

# An immediate one, too: its callback's animation comes after it, so it is not replaced by it.
f = new_frame()
f.x = 3.0
f.animate("x", 0.0, 0, callback=lambda *a: f.animate("x", 8.0, 0.5))
equal((f.x, listed()), (0.0, [("x", False), ("x", True)]), "immediate: the callback's one runs")
mcrfpy.step(0.25)
equal((f.x, listed()), (4.0, [("x", False)]), "immediate: a frame later")
f = new_frame()
again = []
f.animate("x", 1.0, 0, loop=True, callback=lambda *a: again.append(f.animate("x", 8.0, 0.5)))
mcrfpy.step(0.25)
equal((f.x, listed()), (4.5, [("x", False)]), "a looping instant gives way to its callback's one")

# Queued callbacks that queue more instants.
f = new_frame()
order.clear()


def more(t, p, v):
    order.append(v)
    if v < 5.0:
        f.animate("x", v + 1.0, 0, conflict_mode="queue", callback=more)


f.animate("x", 16.0, 0.25)
f.animate("x", 1.0, 0, conflict_mode="queue", callback=more)
mcrfpy.step(0.25)
equal((order, f.x), ([1.0, 2.0, 3.0, 4.0, 5.0], 5.0), "instants queued by an instant's callback")

# A queued callback that runs a chain which itself hands over queued animations.
f = new_frame()
g = mcrfpy.Frame(pos=(0, 0), size=(10, 10))
order.clear()


def run_chain(*args):
    chain = mcrfpy.AnimationChain((g, "x", 1.0, 1.0)).start()
    g.animate("x", 2.0, 0, conflict_mode="queue", callback=note("g"))
    chain.complete()
    order.append("chain")


f.animate("x", 16.0, 0.25)
f.animate("x", 1.0, 0, conflict_mode="queue", callback=run_chain)
f.animate("x", 2.0, 0, conflict_mode="queue", callback=note("f"))
mcrfpy.step(0.25)
equal((g.x, f.x), (2.0, 2.0), "a chain completed inside a queued callback")
equal(sorted(map(str, order)), sorted(["chain", "('g', 2.0)", "('f', 2.0)"]), "each ran once")

# ---- a callback that raises: the frame unwinds, nothing queued is lost ----
f = new_frame()
order.clear()
f.animate("x", 16.0, 0.25)
f.animate("x", 1.0, 0, conflict_mode="queue", callback=lambda *a: 1 / 0)
f.animate("x", 2.0, 0, conflict_mode="queue", callback=note("next"))
f.animate("x", 4.0, 0.25, conflict_mode="queue", callback=note("timed"))
err = raises(ZeroDivisionError, lambda: mcrfpy.step(0.25), "a queued callback that raises")
equal("raised in an Animation callback" in " ".join(getattr(err, "__notes__", [])), True,
      "reported as an animation callback's error")
equal((f.x, order), (1.0, []), "its value is written; nothing after it runs in that frame")
mcrfpy.step(0.25)
equal((f.x, order), (2.0, [("next", 2.0)]), "a caller that carries on gets the rest, in order")
mcrfpy.step(0.25)
equal((f.x, order[1:]), (4.0, [("timed", 4.0)]), "to the last one")

# The animation ahead raises: the instant one behind it waits for the next frame.
f = new_frame()
order.clear()
f.animate("x", 16.0, 0.25, callback=lambda *a: 1 / 0)
f.animate("x", 1.0, 0, conflict_mode="queue", callback=note("instant"))
raises(ZeroDivisionError, lambda: mcrfpy.step(0.25), "the running one's callback raises")
equal((f.x, order), (16.0, []), "the instant one has not started")
mcrfpy.step(0.25)
equal((f.x, order), (1.0, [("instant", 1.0)]), "it starts in the next frame, callback and all")

f = new_frame()
order.clear()
f.animate("x", 16.0, 0.25)
f.animate("x", 1.0, 0, conflict_mode="queue", callback=lambda *a: sys.exit(3))
f.animate("x", 2.0, 0, conflict_mode="queue", callback=note("after exit"))
e = raises(SystemExit, lambda: mcrfpy.step(0.25), "sys.exit() in a queued callback")
equal((getattr(e, "code", None), f.x, order), (3, 1.0, []), "it unwinds step() with its code")

# With exit_on_exception off the error is printed and the queue goes on in the same frame.
f = new_frame()
order.clear()
mcrfpy.config.exit_on_exception = False
f.animate("x", 16.0, 0.25)
f.animate("x", 1.0, 0, conflict_mode="queue", callback=lambda *a: 1 / 0)
f.animate("x", 2.0, 0, conflict_mode="queue", callback=note("next"))
real_stderr, sys.stderr = sys.stderr, io.StringIO()   # run_tests.py fails a printed traceback
try:
    mcrfpy.step(0.25)
finally:
    printed, sys.stderr = sys.stderr.getvalue(), real_stderr
    mcrfpy.config.exit_on_exception = True
equal((printed.count("Traceback (most recent call last)"), printed.count("ZeroDivisionError")), (1, 1),
      "continue mode: the error is reported once, on sys.stderr")
equal((f.x, order), (2.0, [("next", 2.0)]), "continue mode: the queue goes on")

# ---- the target goes away, or the animation is stopped, while it waits ----
f = new_frame()
order.clear()
f.animate("x", 16.0, 0.25)
f.animate("x", 1.0, 0, conflict_mode="queue", callback=note("removed"))
scene.children.remove(f)
mcrfpy.step(0.25)
equal((f.x, order), (1.0, [("removed", 1.0)]), "a removed target still referenced: it runs")

order.clear()
doomed = mcrfpy.Frame(pos=(0, 0), size=(10, 10))
doomed.animate("x", 16.0, 0.25)
q = doomed.animate("x", 1.0, 0, conflict_mode="queue", callback=note("gone"))
del doomed
gc.collect()
equal(q.hasValidTarget(), False, "a waiting animation does not keep its target alive")
mcrfpy.step(0.25)
mcrfpy.step(0.25)
equal((order, listed()), ([], []), "a target that is gone: dropped, no callback")

victim = [mcrfpy.Frame(pos=(0, 0), size=(10, 10))]
victim[0].animate("x", 16.0, 0.25)
victim[0].animate("x", 1.0, 0, conflict_mode="queue", callback=lambda *a: victim.clear())
victim[0].animate("x", 2.0, 0, conflict_mode="queue", callback=note("after death"))
mcrfpy.step(0.25)
gc.collect()
mcrfpy.step(0.25)
equal((victim, order, listed()), ([], [], []), "a callback that drops the target")

f = new_frame()
f.animate("x", 16.0, 0.25)
q = f.animate("x", 1.0, 0, conflict_mode="queue", callback=note("stopped"))
q.stop()
mcrfpy.step(0.25)
equal((f.x, order, q.is_complete), (16.0, [], True), "stopped while waiting: it never runs")

# ---- chains and groups ----
# Queued behind a step whose chain goes on to animate the same property: it runs between them,
# and having taken no time it does not cost the next step its turn.
f = new_frame()
order.clear()
chain = mcrfpy.AnimationChain((f, "x", 16.0, 0.25), (f, "x", 0.0, 0.5)).start()
f.animate("x", 8.0, 0, conflict_mode="queue", callback=note("instant"))
equal((f.x, order), (0.0, []), "queued behind a chain step: nothing yet")
mcrfpy.step(0.25)
equal((f.x, order), (8.0, [("instant", 8.0)]), "it runs when the step ends")
mcrfpy.step(0.25)
equal((f.x, chain.running), (4.0, True), "the next step starts from its value")

# Then one that takes time is still next in line, ahead of the chain's step (#800).
f = new_frame()
chain = mcrfpy.AnimationChain((f, "x", 16.0, 0.25), (f, "x", 0.0, 0.5)).start()
f.animate("x", 8.0, 0, conflict_mode="queue")
f.animate("x", 0.0, 1.0, conflict_mode="queue")
mcrfpy.step(0.25)
mcrfpy.step(0.5)
equal((f.x, chain.running), (4.0, False), "instant, then timed, both ahead of the chain's step")

# The callback stops the chain, takes the property, or raises.
f = new_frame()
ran = []
chain = mcrfpy.AnimationChain((f, "x", 16.0, 0.25), lambda: ran.append(1), (f, "y", 9.0, 0),
                              callback=lambda: ran.append("end")).start()
f.animate("x", 8.0, 0, conflict_mode="queue", callback=lambda *a: chain.stop())
mcrfpy.step(0.25)
mcrfpy.step(0.25)
equal((f.x, f.y, ran, chain.running), (8.0, 0.0, [], False), "its callback stops the chain")

for kind in ("chain", "group"):
    f = new_frame()
    ran.clear()
    if kind == "chain":
        seq = mcrfpy.AnimationChain((f, "x", 16.0, 0.25), lambda: ran.append("call"),
                                    (f, "y", 8.0, 0.5))
    else:
        seq = mcrfpy.AnimationGroup((f, "x", 16.0, 0.25), (f, "y", 8.0, 0.75))
    seq.start()
    f.animate("x", 8.0, 0, conflict_mode="queue", callback=lambda *a: 1 / 0)
    raises(ZeroDivisionError, lambda: mcrfpy.step(0.25), kind + ": the queued callback raises")
    equal((f.x, seq.running, ran), (8.0, True, []), kind + ": it is not the one that failed")
    f.x = 1.0
    mcrfpy.step(0.75)
    equal((f.x, f.y, seq.running, ran), (1.0, 8.0, False, ["call"] if kind == "chain" else []),
          kind + ": it runs on, and the finished step writes nothing more")

# Zero-duration steps of a chain and a group.
f = new_frame()
order.clear()
f.animate("x", 16.0, 1.0)
chain = mcrfpy.AnimationChain((f, "x", 1.0, 0), lambda: order.append(f.x), (f, "x", 2.0, 0),
                              (f, "x", 4.0, 0.25), (f, "x", 5.0, 0),
                              lambda: order.append(f.x)).start()
equal((f.x, order), (2.0, [1.0]), "zero-duration steps run at start(), replacing an animation")
f.animate("x", 9.0, 0, conflict_mode="queue", callback=lambda *a: order.append(f.x))
mcrfpy.step(0.25)
equal((f.x, order, chain.running), (5.0, [1.0, 9.0, 5.0], False),
      "the queued instant runs between the timed step and the zero-duration one")

f = new_frame()
order.clear()
group = mcrfpy.AnimationGroup((f, "x", 3.0, 0), (f, "y", 8.0, 0.25)).start()
equal(f.x, 3.0, "a group's zero-duration step writes at start()")
f.animate("y", 1.0, 0, conflict_mode="queue", callback=note("y"))
f.animate("x", 4.0, 0, conflict_mode="queue", callback=note("x"))
equal((f.x, order), (4.0, [("x", 4.0)]), "a finished member holds nothing")
mcrfpy.step(0.25)
equal((f.y, order[1:], group.running), (1.0, [("y", 1.0)], False), "behind the running member")

# complete() outside a frame hands over at once.
f = new_frame()
order.clear()
chain = mcrfpy.AnimationChain((f, "x", 16.0, 1.0), (f, "y", 3.0, 1.0)).start()
f.animate("x", 8.0, 0, conflict_mode="queue", callback=note("instant"))
chain.complete()
equal((f.x, f.y, order), (8.0, 3.0, [("instant", 8.0)]), "chain.complete() with an instant queued")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
