"""
Regression test for #548 -- the horizontal mouse wheel was dropped.

The horizontal wheel is delivered through the same paths as the vertical one: since #730
that is on_scroll(pos, delta) (the property and a subclass method, on a Frame and a Grid),
with the keyboard modifiers of the last key event. automation.scroll(clicks, pos,
horizontal=True) injects the horizontal wheel. #730 pins the sign: delta.x is positive to
the right, and automation.scroll(+n, horizontal=True) turns it right (delta = (n, 0)). The
backends' raw convention (SFML: positive = left) is negated once, in GameEngine.

The SDL2 diagonal-scroll split (one vertical + one horizontal event) lives in
SDL2Renderer.cpp and is not reachable from a headless test.
"""

import mcrfpy
from mcrfpy import automation
import sys

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


log = []


def entry(name, delta):
    return (name, (delta.x, delta.y), mcrfpy.keyboard.shift)


class SubFrame(mcrfpy.Frame):
    def on_scroll(self, pos, delta):
        log.append(entry("subframe", delta))
        return True


class SubGrid(mcrfpy.Grid):
    def on_scroll(self, pos, delta):
        log.append(entry("subgrid", delta))
        return True


scene = mcrfpy.Scene("issue548")
mcrfpy.current_scene = scene

grid = mcrfpy.Grid(grid_size=(10, 10), texture=mcrfpy.default_texture, pos=(0, 0), size=(160, 160))
grid.on_scroll = lambda p, d: log.append(entry("grid", d)) or True
frame = mcrfpy.Frame(pos=(200, 0), size=(100, 100))
frame.on_scroll = lambda p, d: log.append(entry("frame", d)) or True
subframe = SubFrame(pos=(400, 0), size=(100, 100))
subgrid = SubGrid(grid_size=(10, 10), texture=mcrfpy.default_texture, pos=(0, 200), size=(160, 160))
for d in (grid, frame, subframe, subgrid):
    scene.children.append(d)

TARGETS = [("grid", (40, 40)), ("frame", (220, 20)),
           ("subframe", (420, 20)), ("subgrid", (40, 240))]


def events_at(pos, action):
    del log[:]
    automation.moveTo(pos)
    action(pos)
    mcrfpy.step(0.01)
    return list(log)


for name, pos in TARGETS:
    got = events_at(pos, lambda p: automation.scroll(1, p, horizontal=True))
    check(got == [(name, (1.0, 0.0), False)],
          "%s: horizontal +1 -> delta (1, 0), right, got %r" % (name, got))
    got = events_at(pos, lambda p: automation.scroll(-2, p, horizontal=True))
    check(got == [(name, (-2.0, 0.0), False)],
          "%s: horizontal -2 -> delta (-2, 0), left, got %r" % (name, got))
    # vertical unchanged, one event per axis
    got = events_at(pos, lambda p: automation.scroll(1, p))
    check(got == [(name, (0.0, 1.0), False)],
          "%s: vertical +1 -> delta (0, 1), got %r" % (name, got))
    # a diagonal scroll is two events, one per axis
    got = events_at(pos, lambda p: (automation.scroll(1, p), automation.scroll(1, p, horizontal=True)))
    check([g[1] for g in got] == [(0.0, 1.0), (1.0, 0.0)],
          "%s: diagonal -> (0, 1) then (1, 0), got %r" % (name, got))

# Modifiers are carried, as for vertical scroll.
automation.keyDown("shiftleft")
got = events_at((220, 20), lambda p: automation.scroll(-1, p, horizontal=True))
automation.keyUp("shiftleft")
check(got == [("frame", (-1.0, 0.0), True)],
      "shift held -> modifiers carried on the horizontal wheel, got %r" % got)

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
