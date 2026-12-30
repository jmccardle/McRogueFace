"""#841: conflict_mode='queue' never passes an animation already queued on the property.

When an animation ended, its callback ran before the next in the queue had started: the
property looked free, so one queued by the callback started at once, ahead of those already
waiting. The same after stop(). It now goes behind them, whatever its duration.
"""
import sys

import mcrfpy

failures = []


def equal(got, expected, what):
    if got != expected:
        failures.append(what)
        print("FAIL: %s: got %r, expected %r" % (what, got, expected))


log = []


def note(name):
    return lambda *args: log.append(name)


for b, c, d in ((0.125, 0.125, 0.125), (0, 0, 0), (0.125, 0, 0.125), (0, 0.125, 0)):
    f = mcrfpy.Frame(pos=(0, 0), size=(9, 9))
    log.clear()

    def first(*args):
        log.append("A")
        f.animate("x", 3.0, c, conflict_mode="queue", callback=note("C"))
        f.animate("x", 4.0, d, conflict_mode="queue", callback=note("D"))

    f.animate("x", 1.0, 0.125, callback=first)
    f.animate("x", 2.0, b, conflict_mode="queue", callback=note("B"))
    for _ in range(6):
        mcrfpy.step(0.125)
    equal((log, f.x), (["A", "B", "C", "D"], 4.0), "durations %r" % ((b, c, d),))

# From the callback of an instant one, with others waiting in the queue and with others asked
# for in the same update.
f = mcrfpy.Frame(pos=(0, 0), size=(9, 9))
g = mcrfpy.Frame(pos=(0, 0), size=(9, 9))
log.clear()


def instant(name, then=None):
    def cb(*args):
        log.append(name)
        if then:
            f.animate("x", 9.0, 0, conflict_mode="queue", callback=note(then))
    f.animate("x", 5.0, 0, conflict_mode="queue", callback=cb)


f.animate("x", 1.0, 0.125)
instant("i1", then="i3")
instant("i2")
mcrfpy.step(0.125)
equal(log, ["i1", "i2", "i3"], "queued by a queued instant's callback")

log.clear()
g.animate("x", 1.0, 0.125, callback=lambda *a: (instant("p1", then="p3"), instant("p2")))
f.animate("x", 1.0, 0.125)
mcrfpy.step(0.125)
equal(log, ["p1", "p2", "p3"], "queued in the update, then by one of those")

# After stop(), from outside a frame.
log.clear()
a = f.animate("x", 1.0, 5.0)
f.animate("x", 2.0, 0.125, conflict_mode="queue", callback=note("B"))
a.stop()
f.animate("x", 3.0, 0, conflict_mode="queue", callback=note("C"))
equal(log, [], "after stop(): it waits, the first in the queue has not run")
for _ in range(3):
    mcrfpy.step(0.125)
equal((log, f.x), (["B", "C"], 3.0), "after stop(): in order")

# Those stopped or on another property are not in the way.
b = f.animate("x", 2.0, 5.0)
q = f.animate("x", 2.0, 5.0, conflict_mode="queue")
f.animate("y", 2.0, 5.0)
f.animate("y", 3.0, 5.0, conflict_mode="queue")
b.stop()
q.stop()
f.animate("x", 8.0, 0, conflict_mode="queue")
equal(f.x, 8.0, "nothing waits on the property: at once")

# 'replace' does not wait: it takes the property, and the queue goes on after it.
log.clear()
f.animate("w", 1.0, 0.125, callback=lambda *a: f.animate("w", 9.0, 0.125, callback=note("R")))
f.animate("w", 2.0, 0, conflict_mode="queue", callback=note("B"))
for _ in range(3):
    mcrfpy.step(0.125)
equal((log, f.w), (["R", "B"], 2.0), "'replace' from the callback goes first")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
