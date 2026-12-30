"""A zero-duration animate() on a property nothing else is animating takes effect at once.

Written against the engine before #803 moved the write from the start functions into the
AnimationManager; every check here passed on both. For each kind of target, each conflict
mode, and outside and inside a frame: the value is written and the callback runs before
animate() returns (the value first), the callback is not run again, and mcrfpy.animations
lists the finished animation after animate() returns, but not during its callback, until the
next update.
"""
import io
import os
import sys
import tempfile

import mcrfpy

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__))))
from _skin_gltf import write_skinned_gltf  # noqa: E402

failures = []


def equal(got, expected, what):
    if got != expected:
        failures.append(what)
        print("FAIL: %s: got %r, expected %r" % (what, got, expected))


scene = mcrfpy.Scene("instant")
mcrfpy.current_scene = scene


def new_frame():
    f = mcrfpy.Frame(pos=(0, 0), size=(10, 10))
    scene.children.append(f)
    return f


def listed():
    return [(a.property, a.is_complete) for a in mcrfpy.animations]


def reset_engine():
    for a in mcrfpy.animations:
        a.stop()
    mcrfpy.step(0.0625)
    equal(listed(), [], "nothing runs between cases")


IDENT = (0.0, 0.0, 0.0, 1.0)
tmp = tempfile.mkdtemp(prefix="mcrf_instant_")
model = mcrfpy.Model3D(write_skinned_gltf(
    os.path.join(tmp, "b.gltf"),
    [("b0", -1, (0, 0, 0), IDENT, (1, 1, 1)), ("b1", 0, (0, 1, 0), IDENT, (1, 1, 1))],
    [((0, 0.5, 0), (0.1, 0.4, 0.1), 0), ((0, 1.5, 0), (0.1, 0.4, 0.1), 1)]))

grid = mcrfpy.Grid(grid_size=(4, 4), pos=(0, 0), size=(64, 64), texture=mcrfpy.default_texture)
scene.children.append(grid)
entity = mcrfpy.Entity((1, 1), grid=grid)
layer = mcrfpy.ColorLayer(name="fog", z_index=1)
grid.add_layer(layer)
caption = mcrfpy.Caption(text="", pos=(0, 0))
scene.children.append(caption)
frame = new_frame()
e3 = mcrfpy.Entity3D(model=model)


def xy(v):
    return (v.x, v.y)


# (what, target, property, two values to set, how to read it back)
TARGETS = [
    ("Frame.x", frame, "x", 40.0, 70.0, lambda: frame.x),
    ("Frame.pos", frame, "pos", (3.0, 4.0), (5.0, 6.0), lambda: xy(frame.pos)),
    ("Frame.fill_color", frame, "fill_color", (1, 2, 3, 4), (5, 6, 7, 8),
     lambda: tuple(getattr(frame.fill_color, c) for c in "rgba")),
    ("Caption.text", caption, "text", "one", "two", lambda: caption.text),
    ("Grid.zoom", grid, "zoom", 2.0, 3.0, lambda: grid.zoom),
    ("Entity.draw_pos", entity, "draw_pos", (2.0, 3.0), (3.0, 1.0), lambda: xy(entity.draw_pos)),
    ("Entity.sprite_index", entity, "sprite_index", 7, 9, lambda: entity.sprite_index),
    ("Entity3D.world_x", e3, "world_x", 2.5, 4.5, lambda: e3.world_pos[0]),
    ("Entity3D bone", e3, "bone[1].translation", (0.0, 2.0, 0.0), (0.0, 3.0, 0.0),
     lambda: tuple(e3.get_bone_pose(1)[1])),
    ("ColorLayer.offset", layer, "offset", (1.0, 2.0), (2.0, 1.0), lambda: xy(layer.offset)),
]


def args_value(v):
    return xy(v) if hasattr(v, "x") else tuple(getattr(v, c) for c in "rgba") \
        if hasattr(v, "r") else v


# Outside a frame, every target kind.
for what, target, prop, value, value2, read in TARGETS:
    seen = []

    def cb(t, p, v):
        seen.append((t is target, p, args_value(v), read(), listed()))

    a = target.animate(prop, value, 0, callback=cb)
    equal(read(), value, what + ": written when animate() returns")
    equal(seen, [(True, a.property, value, value, [])],
          what + ": the callback ran in animate(), after the write, before it is listed")
    equal(type(a).__name__, "Animation", what + ": animate() returns the Animation")
    equal((a.is_complete, a.duration, a.elapsed), (True, 0.0, 0.0), what + ": it is complete")
    equal(listed(), [(a.property, True)], what + ": listed, complete, until the next update")
    # A finished instant holds nothing: none of the modes sees a conflict.
    for mode in ("error", "queue", "replace"):
        target.animate(prop, value2 if mode != "queue" else value, 0, conflict_mode=mode)
        equal(read(), value2 if mode != "queue" else value, "%s: %s writes at once" % (what, mode))
    equal(len(mcrfpy.animations), 4, what + ": all four listed")
    mcrfpy.step(0.25)
    equal(listed(), [], what + ": gone after an update")
    equal(len(seen), 1, what + ": the callback ran once")
    equal(read(), value2, what + ": the last value stays")

# Inside a frame: from a timer callback (before the animations update) and from another
# animation's callback (during it).
for where in ("timer", "animation"):
    for mode in ("replace", "queue", "error"):
        reset_engine()
        f = new_frame()
        name = "in a %s callback, %s" % (where, mode)
        log = []

        def inside(*args):
            before = len(mcrfpy.animations) if where == "timer" else None
            a = f.animate("x", 5.0, 0, conflict_mode=mode,
                          callback=lambda t, p, v: log.append(("cb", f.x, v)))
            log.append(("returned", f.x, a.is_complete))
            if where == "timer":
                log.append(len(mcrfpy.animations) - before)

        if where == "timer":
            mcrfpy.Timer("t", inside, 250, once=True)
        else:
            f.animate("y", 1.0, 0.25, callback=inside)
        mcrfpy.step(0.25)
        equal(log, [("cb", 5.0, 5.0), ("returned", 5.0, True)] + ([1] if where == "timer" else []),
              name + ": written, then the callback, then animate() returns")
        equal(listed(), [] if where == "timer" else [("x", True)], name + ": the list after the frame")
        mcrfpy.step(0.25)
        equal(listed(), [], name + ": the list a frame later")
        equal(len(log), 3 if where == "timer" else 2, name + ": the callback ran once")

# A delta is relative to the value now; an easing that ends at 0 leaves the value as it was.
reset_engine()
f = new_frame()
f.x = 7.0
f.animate("x", 3.0, 0, delta=True)
equal(f.x, 10.0, "a delta adds to the value now")
f.animate("x", 99.0, 0, mcrfpy.Easing.PING_PONG)
equal(f.x, 10.0, "a ping-pong easing ends where it began")

# loop=True: written every frame and holding the property until stopped; the callback runs once.
reset_engine()
f = new_frame()
calls = []
a = f.animate("x", 9.0, 0, loop=True, callback=lambda *args: calls.append(args[2]))
equal((f.x, calls, a.is_complete), (9.0, [9.0], False), "a looping instant writes at once")
f.x = 1.0
mcrfpy.step(0.25)
equal((f.x, calls, listed()), (9.0, [9.0], [("x", False)]), "a looping instant writes every frame")
try:
    f.animate("x", 0.0, 0, conflict_mode="error")
    equal("no error", "RuntimeError", "a looping instant holds the property")
except RuntimeError:
    pass
a.stop()

# A callback that starts something on another property.
reset_engine()
f = new_frame()
f.animate("x", 5.0, 0, callback=lambda *args: f.animate("y", 8.0, 0.5))
equal(listed(), [("y", False), ("x", True)], "the callback's animation is listed first")
mcrfpy.step(0.25)
equal((f.x, f.y), (5.0, 4.0), "the callback's animation runs")

# A raising callback. Outside a frame it is printed and animate() returns (continue mode, so
# that this run does not latch exit status 1, #569); inside one step() raises it.
reset_engine()
f = new_frame()
mcrfpy.config.exit_on_exception = False
real_stderr, sys.stderr = sys.stderr, io.StringIO()   # run_tests.py fails a printed traceback
try:
    a = f.animate("x", 5.0, 0, callback=lambda *args: 1 / 0)
finally:
    printed, sys.stderr = sys.stderr.getvalue(), real_stderr
equal((printed.count("Traceback (most recent call last)"), printed.count("ZeroDivisionError")), (1, 1),
      "a raising callback outside a frame: the error is reported once, on sys.stderr")
equal((f.x, listed()), (5.0, [("x", True)]), "a raising callback outside a frame")
mcrfpy.config.exit_on_exception = True
mcrfpy.step(0.25)
returned = []


def raising_inside(timer, runtime):
    returned.append(f.animate("x", 6.0, 0, callback=lambda *args: 1 / 0).is_complete)


mcrfpy.Timer("r", raising_inside, 250, once=True)
try:
    mcrfpy.step(0.25)
    equal("no error", "ZeroDivisionError", "a raising callback inside a frame")
except ZeroDivisionError:
    pass
equal((f.x, returned), (6.0, [True]), "the value is written and animate() returned")
mcrfpy.step(0.25)
equal(listed(), [], "nothing is left")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
