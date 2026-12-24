"""#804: a finished or stopped animation that Python still references holds no lock.

A property lock is free when its animation is complete or stopped, whatever its reference
count: a queued animation starts, 'error' does not raise, and the property is not reported
as animating, while the old Animation object is kept alive.
"""
import sys

import mcrfpy

failures = []


def check(cond, what):
    if not cond:
        failures.append(what)
        print("FAIL:", what)


scene = mcrfpy.Scene("r804")
mcrfpy.current_scene = scene


def new_frame():
    f = mcrfpy.Frame(pos=(0, 0), size=(10, 10))
    scene.children.append(f)
    return f


# Completion: `a` is kept alive through it.
f = new_frame()
a = f.animate("x", 100.0, 0.5)
f.animate("x", 0.0, 0.5, conflict_mode="queue")
mcrfpy.step(0.5)                         # a completes; the queued one starts
check(a.is_complete, "a completed")
mcrfpy.step(0.25)
check(f.x == 50.0, "the queued animation started when a completed, with a alive (x=%r)" % f.x)
mcrfpy.step(0.25)

# Stop: `b` is kept alive through it.
b = f.animate("y", 100.0, 1.0)
f.animate("y", 40.0, 0.25, conflict_mode="queue")
mcrfpy.step(0.25)
b.stop()
mcrfpy.step(0.0625)                      # the queue is looked at after the update
mcrfpy.step(0.25)
check(f.y == 40.0, "the queued animation started when b was stopped, with b alive (y=%r)" % f.y)

# A finished, kept animation neither raises 'error' nor blocks a new one.
c = f.animate("w", 20.0, 0.25)
mcrfpy.step(0.25)
check(c.is_complete, "c completed")
try:
    f.animate("w", 30.0, 0.25, conflict_mode="error")
    check(True, "")
except RuntimeError as e:
    check(False, "'error' after a kept, finished animation raised: %s" % e)
mcrfpy.step(0.25)
check(f.w == 30.0, "the new animation ran (w=%r)" % f.w)
d = f.animate("h", 20.0, 1.0)
d.stop()
try:
    f.animate("h", 30.0, 0.25, conflict_mode="error")
except RuntimeError as e:
    check(False, "'error' after a kept, stopped animation raised: %s" % e)
del a, b, c, d

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
