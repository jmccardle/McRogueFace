"""#840: mcrfpy.animations is whole while a callback runs.

The update ran callbacks inside std::remove_if, so an animation that ended earlier in the same
update had left an empty slot: a callback reading mcrfpy.animations got an Animation with
nothing in it, and reading its attributes crashed. A finalizer run by dropping a finished
animation's callback could see the same.

What a callback sees now: every animation the update began with, in the order they started,
those that ended or were stopped in this update included (is_complete True). They leave when
the update ends; one started by a callback joins then.
"""
import sys

import mcrfpy

failures = []


def equal(got, expected, what):
    if got != expected:
        failures.append(what)
        print("FAIL: %s: got %r, expected %r" % (what, got, expected))


def listed():
    return [(a.property, a.duration, a.is_complete) for a in mcrfpy.animations]


# Null-data Animations raise; they never crash.
f = mcrfpy.Frame(pos=(0, 0), size=(9, 9))
Animation = type(f.animate("x", 0.0, 0))
mcrfpy.step(0.125)
empty = Animation.__new__(Animation)
equal("uninitialized" in repr(empty), True, "repr of an empty Animation")
uses = {name: (lambda name=name: getattr(empty, name)) for name in
        ("property", "duration", "elapsed", "is_complete", "is_delta", "is_looping", "hold")}
uses.update({
    "start": lambda: empty.start(f), "update": lambda: empty.update(0.1),
    "get_current_value": lambda: empty.get_current_value(), "complete": lambda: empty.complete(),
    "stop": lambda: empty.stop(), "hasValidTarget": lambda: empty.hasValidTarget()})
for name, use in uses.items():
    try:
        use()
        equal("no error", "RuntimeError", "an empty Animation: " + name)
    except RuntimeError as e:
        equal("not initialized" in str(e), True, "the message of " + name)

# Ended before, running, stopped by the callback, ending now, ending after.
frames = [mcrfpy.Frame(pos=(0, 0), size=(9, 9)) for _ in range(6)]
seen = []


def cb(target, prop, value):
    stop_me.stop()
    frames[5].animate("x", 1.0, 5.0)
    seen.append(listed())


frames[0].animate("x", 5.0, 0.125)
frames[1].animate("y", 5.0, 9.0)
stop_me = frames[2].animate("w", 5.0, 8.0)
frames[3].animate("h", 5.0, 0.25, callback=cb)
frames[4].animate("opacity", 0.5, 0.25, callback=cb)
mcrfpy.step(0.25)
base = [("x", 0.125, True), ("y", 9.0, False), ("w", 8.0, True), ("h", 0.25, True)]
equal(seen[0], base + [("opacity", 0.25, False)], "in the first callback")
equal(seen[1], base + [("opacity", 0.25, True)], "in the second")
# 'w' was stopped after its turn in this update: it leaves in the next, as always
equal([p for p, d, c in listed()], ["y", "w", "x"], "after the update")
mcrfpy.step(0.125)
equal(listed(), [("y", 9.0, False), ("x", 5.0, False)], "an update later")


class Reader:
    """A callback whose finalizer reads the lists: it runs when the engine drops it."""

    def __call__(self, *args):
        pass

    def __del__(self):
        dropped.append(listed())
        [s.running for s in mcrfpy.animation_sequences]
        g.animate("y", 1.0, 0.0625, conflict_mode="queue")


# ... dropped with a finished animation.
for a in mcrfpy.animations:
    a.stop()
del a, stop_me
mcrfpy.step(0.125)
dropped = []
g = mcrfpy.Frame(pos=(0, 0), size=(9, 9))
g.animate("x", 5.0, 0.125, callback=Reader())
frames[0].animate("x", 5.0, 9.0)
frames[1].animate("x", 5.0, 0.125, callback=Reader())
frames[2].animate("x", 5.0, 9.0)
mcrfpy.step(0.125)
equal(dropped, [[("x", 9.0, False)] * 2] * 2, "in a finalizer, the finished ones are gone")

# ... with animations dropped from the queue, whose finalizers take from the queue.
for a in mcrfpy.animations:
    a.stop()
del a
mcrfpy.step(0.125)
mcrfpy.step(0.125)
order = []


class Completer:
    def __call__(self, *args):
        order.append("never")

    def __del__(self):
        chain.complete()


h = mcrfpy.Frame(pos=(0, 0), size=(9, 9))
chain = mcrfpy.AnimationChain((h, "x", 4.0, 5.0)).start()
g.animate("w", 1.0, 5.0)
g.animate("w", 2.0, 0.5, conflict_mode="queue", callback=Completer()).stop()
h.animate("x", 7.0, 0, conflict_mode="queue", callback=lambda *a: order.append("h"))
for i in range(3):
    g.animate("w", 3.0 + i, 0, conflict_mode="queue")
mcrfpy.step(0.125)
equal((h.x, order, chain.running), (7.0, ["h"], False), "a finalizer that hands the queue over")

# ... and with a finished chain, by its own callback object.
dropped.clear()
mcrfpy.AnimationChain((h, "y", 4.0, 0.125), callback=Reader()).start()
keep = mcrfpy.AnimationChain((h, "w", 4.0, 5.0)).start()
mcrfpy.step(0.125)
equal((len(dropped), mcrfpy.animation_sequences), (1, (keep,)), "a finished chain's finalizer")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
