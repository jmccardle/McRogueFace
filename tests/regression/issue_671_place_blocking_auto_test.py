"""#671 part 2: MeshLayer.place_blocking_auto is reachable from Python.

It marks the navigation cells under a model placed as add_mesh places it (bounds,
scale, yaw, position) and returns them as (grid_pos, footprint), the arguments
Viewport3D.place_blocking takes. Unlike the unbound C++ it replaces, rotation counts,
the footprint covers the bounds exactly, and every refusal raises: a detached layer,
a viewport with no grid, a footprint wholly off the grid.
"""
import sys

import mcrfpy

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def error_of(exc, fn, *a, **kw):
    try:
        fn(*a, **kw)
    except exc as e:
        return str(e)
    except Exception as e:
        print("     (raised %s: %s)" % (type(e).__name__, e))
        return None
    return None


def blocked(vp):
    w, d = vp.grid_size
    return {(x, z) for z in range(d) for x in range(w) if not vp.at(x, z).walkable}


def cells(rect):
    (x, z), (w, d) = rect
    return {(x + i, z + j) for j in range(d) for i in range(w)}


cube2 = mcrfpy.Model3D.cube(2.0)   # bounds -1..1 on every axis
unit = mcrfpy.Model3D.cube(1.0)    # bounds -0.5..0.5

# --- refusals -------------------------------------------------------------------------
detached = mcrfpy.MeshLayer("loose")
check(hasattr(detached, "place_blocking_auto"), "MeshLayer.place_blocking_auto exists")
msg = error_of(RuntimeError, detached.place_blocking_auto, cube2, (5.0, 0.0, 5.0))
check(msg is not None and "Viewport3D" in msg, "a detached layer raises RuntimeError: %r" % msg)

vp = mcrfpy.Viewport3D(pos=(0, 0), size=(160, 120))
layer = vp.add_layer("props")
msg = error_of(RuntimeError, layer.place_blocking_auto, cube2, (5.0, 0.0, 5.0))
check(msg is not None and "grid_size" in msg, "a viewport with no grid raises RuntimeError: %r" % msg)

vp.grid_size = (20, 20)
check(error_of(TypeError, layer.place_blocking_auto, "cube", (5.0, 0.0, 5.0)) is not None,
      "a non-Model3D model raises TypeError")
check(error_of(ValueError, layer.place_blocking_auto, cube2, (5.0, 0.0, 5.0), scale=-1.0) is not None,
      "a non-positive scale raises ValueError")
msg = error_of(ValueError, layer.place_blocking_auto, cube2, (-10.0, 0.0, -10.0))
check(msg is not None and "20x20" in msg, "a footprint wholly off the grid raises ValueError: %r" % msg)
check(blocked(vp) == set(), "refused calls mark nothing")

# --- the footprint covers the bounds exactly ---------------------------------------
rect = layer.place_blocking_auto(cube2, (5.0, 0.0, 5.0))
check(rect == ((4, 4), (2, 2)), "a 2-unit cube at (5, 5) covers cells 4..5 (got %r)" % (rect,))
check(blocked(vp) == cells(rect), "exactly those cells are blocked: %r" % sorted(blocked(vp)))
check(not vp.at(4, 4).transparent, "transparent defaults to False")
vp.place_blocking(*rect, walkable=True, transparent=True)
check(blocked(vp) == set(), "place_blocking(*rect, walkable=True) undoes it")

# --- scale and rotation count (the old C++ ignored rotation) -------------------------
rect = layer.place_blocking_auto(unit, (10.25, 0.0, 10.25), scale=(4.0, 1.0, 1.0))
check(rect == ((8, 9), (5, 2)), "a 4x1 box: x 8.25..12.25, z 9.75..10.75 (got %r)" % (rect,))
vp.place_blocking(*rect, walkable=True, transparent=True)
rect = layer.place_blocking_auto(unit, (10.25, 0.0, 10.25), rotation=90.0, scale=(4.0, 1.0, 1.0))
check(rect == ((9, 8), (2, 5)), "turned 90 degrees it is 1x4 (got %r)" % (rect,))
check(blocked(vp) == cells(rect), "the turned footprint is what is blocked")
vp.place_blocking(*rect, walkable=True, transparent=True)

# --- flags, cell_size and the grid's edge -----------------------------------------------
rect = layer.place_blocking_auto(cube2, (5.0, 0.0, 5.0), walkable=True, transparent=False)
check(vp.at(4, 4).walkable and not vp.at(4, 4).transparent, "walkable/transparent are applied as given")
vp.place_blocking(*rect, walkable=True, transparent=True)

vp.cell_size = 2.0
rect = layer.place_blocking_auto(cube2, (5.0, 0.0, 5.0))
check(rect == ((2, 2), (1, 1)), "cell_size 2: world 4..6 is cell 2 (got %r)" % (rect,))
vp.place_blocking(*rect, walkable=True, transparent=True)
vp.cell_size = 0.3
rect = layer.place_blocking_auto(mcrfpy.Model3D.cube(0.9), (0.45, 0.0, 0.45))
check(rect == ((0, 0), (3, 3)), "cell_size 0.3: world 0..0.9 is cells 0..2, not 0..3 (got %r)" % (rect,))
vp.place_blocking(*rect, walkable=True, transparent=True)
vp.cell_size = 1.0

# --- edges exactly on cell boundaries after a quarter turn (float cos(90) != 0) ---------
for deg in (90.0, 270.0, -90.0):
    rect = layer.place_blocking_auto(unit, (10.0, 0.0, 2.5), rotation=deg, scale=(1.0, 1.0, 10.0))
    check(rect == ((5, 2), (10, 1)), "a 1x10 box turned %g degrees covers x 5..14, z 2 only (got %r)" % (deg, rect))
    vp.place_blocking(*rect, walkable=True, transparent=True)
rect = layer.place_blocking_auto(unit, (10.5, 0.0, 2.5), rotation=180.0, scale=(1.0, 1.0, 4.0))
check(rect == ((10, 0), (1, 5)), "turned 180 degrees: x 10 only, z 0..4 (got %r)" % (rect,))
vp.place_blocking(*rect, walkable=True, transparent=True)

# --- a huge position is off the grid, not an int overflow ------------------------------
for pos in ((1e10, 0.0, 5.0), (-1e10, 0.0, 5.0), (5.0, 0.0, 3e9)):
    msg = error_of(ValueError, layer.place_blocking_auto, cube2, pos)
    check(msg is not None, "a footprint at %r raises ValueError: %r" % (pos, msg))
check(blocked(vp) == set(), "nothing is left blocked by the cases above")

rect = layer.place_blocking_auto(mcrfpy.Model3D.cube(4.0), (0.5, 0.0, 0.5))
check(rect == ((0, 0), (3, 3)), "a footprint over the edge is clipped to the grid (got %r)" % (rect,))
check(blocked(vp) == cells(rect), "only on-grid cells are blocked")

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
