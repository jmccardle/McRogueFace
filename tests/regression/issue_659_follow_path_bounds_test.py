"""Entity3D.follow_path validates every step against its viewport's grid before queuing.

It accepted off-grid cells ([(-5, 1000000)] walked the entity there) and an AStarPath built
on another, larger grid (a 3x3 viewport's entity followed a 10x10 2D path off its grid).
Now every step, of a list or of an AStarPath, must be a cell of the entity's viewport grid:
ValueError naming the first bad step, and nothing is queued (the walk in progress, if any,
is unchanged). An entity in no viewport has no grid to check against: its steps are queued
unchecked, as before, and walk once it is in a viewport.
"""
import sys

import mcrfpy

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)


def walk(n=12):
    for _ in range(n):
        mcrfpy.step(0.2)


def raises_bounds(label, fn, cell):
    try:
        fn()
    except ValueError as ex:
        check(str(cell) in str(ex) and "out of grid bounds" in str(ex), f"{label}: message {ex!r}")
        return
    except Exception as ex:
        check(False, f"{label}: expected ValueError, got {type(ex).__name__}: {ex}")
        return
    check(False, f"{label}: expected ValueError, nothing raised")


vp = mcrfpy.Viewport3D(pos=(0, 0), size=(64, 64))
vp.grid_size = (3, 3)
e = mcrfpy.Entity3D(pos=(0, 0))
vp.entities.append(e)

# list form: every step checked, the bad one named, nothing queued
for bad, path in (((-5, 1000000), [(-5, 1000000)]),
                  ((3, 0), [(1, 0), (2, 0), (3, 0)]),
                  ((0, -1), [(0, 1), (0, -1), (1, 1)])):
    raises_bounds(f"follow_path({path})", lambda: e.follow_path(path), bad)
    walk()
    check(tuple(e.pos) == (0, 0), f"follow_path({path}) moved the entity to {e.pos}")
raises_bounds("follow_path(append=True)", lambda: e.follow_path([(1, 1), (9, 9)], append=True), (9, 9))
walk()
check(tuple(e.pos) == (0, 0), f"append form moved the entity to {e.pos}")

# a valid path still walks
e.follow_path([(1, 0), (2, 0), (2, 1)])
walk()
check(tuple(e.pos) == (2, 1), f"valid path ended at {e.pos}")

# a failed follow_path leaves a walk in progress alone
e.follow_path([(1, 1), (0, 1), (0, 0)])
raises_bounds("mid-walk bad path", lambda: e.follow_path([(5, 5)]), (5, 5))
walk()
check(tuple(e.pos) == (0, 0), f"the walk in progress was changed: {e.pos}")

# AStarPath form: one built on another, larger grid
g = mcrfpy.Grid(grid_size=(10, 10), texture=mcrfpy.default_texture)
for x in range(10):
    for y in range(10):
        g.at(x, y).walkable = True
ap = g.find_path((0, 0), (9, 9))
check(ap is not None, "setup: no 2D path")
raises_bounds("follow_path(AStarPath from a 10x10 grid)", lambda: e.follow_path(ap), (3, 3))
walk()
check(tuple(e.pos) == (0, 0), f"AStarPath form moved the entity to {e.pos}")
check(ap.remaining == 9, "follow_path consumed the AStarPath")
# an AStarPath from this viewport is followed
own = vp.find_path((0, 0), (2, 2))
e.follow_path(own)
walk()
check(tuple(e.pos) == (2, 2), f"own AStarPath ended at {e.pos}")

# no viewport: no grid to check against; the steps are queued unchecked (unchanged)
loose = mcrfpy.Entity3D(pos=(0, 0))
loose.follow_path([(40, 40)])
check(tuple(loose.pos) == (40, 40), f"an entity in no viewport: {loose.pos}")

if failures:
    print("FAIL")
    for f in failures:
        print("  " + f)
    sys.exit(1)
print("PASS")
sys.exit(0)
