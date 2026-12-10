"""#638: Viewport3D.apply_threshold / apply_heightmap raise on a HeightMap whose size
differs from the navigation grid.

Before: apply_threshold returned None and changed nothing; apply_heightmap silently
resized the grid to the map, discarding every cell's walkable/transparent/cost data.
Now both raise ValueError naming both sizes and suggesting the fix (#638 decision,
same style as #625), and leave the grid as it was. On a grid that was never sized
(0x0) either call sets grid_size to the map's size instead: both ways of creating
the initial grid are valid.
"""
import sys

import mcrfpy

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def error_of(exc, fn, *a, **kw):
    """The message of the `exc` that fn raises, or None (no raise, or another type)."""
    try:
        fn(*a, **kw)
    except exc as e:
        return str(e)
    except Exception as e:
        print("     (raised %s: %s)" % (type(e).__name__, e))
        return None
    return None


vp = mcrfpy.Viewport3D(pos=(0, 0), size=(160, 120))
vp.grid_size = (20, 20)
vp.at(3, 4).walkable = False          # state a resize would discard
vp.at(5, 6).height = 2.5

small = mcrfpy.HeightMap((10, 10), fill=0.5)

# --- apply_threshold -------------------------------------------------------------
msg = error_of(ValueError, vp.apply_threshold, small, 0.0, 1.0, walkable=False)
check(msg is not None, "apply_threshold with a 10x10 map on a 20x20 grid raises ValueError")
if msg:
    check("10x10" in msg and "20x20" in msg, "the message names both sizes: %r" % msg)
    check("grid_size" in msg and "copy_from" in msg, "the message suggests the fix: %r" % msg)
check(vp.at(0, 0).walkable, "a refused apply_threshold changes nothing")

# --- apply_heightmap --------------------------------------------------------------
msg = error_of(ValueError, vp.apply_heightmap, small, 1.0)
check(msg is not None, "apply_heightmap with a 10x10 map on a 20x20 grid raises ValueError")
if msg:
    check("10x10" in msg and "20x20" in msg, "the message names both sizes: %r" % msg)
    check("grid_size" in msg and "copy_from" in msg, "the message suggests the fix: %r" % msg)
check(vp.grid_size == (20, 20), "the grid is not resized (got %r)" % (vp.grid_size,))
check(not vp.at(3, 4).walkable, "cell data survives a refused apply_heightmap")
check(abs(vp.at(5, 6).height - 2.5) < 1e-6, "cell heights survive a refused apply_heightmap")

# Non-square: width and depth are not confused
wide = mcrfpy.HeightMap((20, 10))
msg = error_of(ValueError, vp.apply_heightmap, wide)
check(msg is not None and "20x10" in msg, "a 20x10 map on a 20x20 grid raises, naming 20x10: %r" % msg)

# --- matching sizes work as before -------------------------------------------------
hm = mcrfpy.HeightMap((20, 20), fill=0.25)
hm[7, 2] = 0.9
vp.apply_heightmap(hm, 4.0)
check(abs(vp.at(0, 0).height - 1.0) < 1e-5, "apply_heightmap sets height = value * y_scale")
check(abs(vp.at(7, 2).height - 3.6) < 1e-5, "apply_heightmap indexes (x, z) as the map's (x, y)")
check(not vp.at(3, 4).walkable, "a matching apply_heightmap keeps walkable data")
vp.apply_threshold(hm, 0.8, 1.0, walkable=False)
check(not vp.at(7, 2).walkable and vp.at(0, 0).walkable,
      "apply_threshold marks only the cells in range")

# --- the never-sized branch: a 0x0 grid takes the map's size -----------------------------
fresh = mcrfpy.Viewport3D(pos=(0, 0), size=(160, 120))
check(fresh.grid_size == (0, 0), "a new viewport's grid is 0x0 (got %r)" % (fresh.grid_size,))
fresh.apply_heightmap(mcrfpy.HeightMap((12, 8), fill=0.5), 2.0)
check(fresh.grid_size == (12, 8), "apply_heightmap on a never-sized grid sets grid_size to the "
      "map's size (got %r)" % (fresh.grid_size,))
check(abs(fresh.at(11, 7).height - 1.0) < 1e-5, "the never-sized grid got the heights")
msg = error_of(ValueError, fresh.apply_heightmap, mcrfpy.HeightMap((5, 5)))
check(msg is not None and "5x5" in msg and "12x8" in msg,
      "once sized, a different map raises: %r" % msg)
check(fresh.grid_size == (12, 8), "and the grid keeps its size")
doc = mcrfpy.Viewport3D.apply_heightmap.__doc__
check("never" in doc and "sets grid_size" in doc and "raises ValueError" in doc,
      "the docstring states the never-sized rule")

# --- the never-sized branch, apply_threshold: same rule as apply_heightmap -----------
fresh2 = mcrfpy.Viewport3D(pos=(0, 0), size=(160, 120))
check(fresh2.grid_size == (0, 0), "a new viewport's grid is 0x0 (got %r)" % (fresh2.grid_size,))
thm = mcrfpy.HeightMap((12, 8), fill=0.5)
thm[3, 2] = 0.9
fresh2.apply_threshold(thm, 0.8, 1.0, walkable=False)
check(fresh2.grid_size == (12, 8), "apply_threshold on a never-sized grid sets grid_size to the "
      "map's size (got %r)" % (fresh2.grid_size,))
check(not fresh2.at(3, 2).walkable and fresh2.at(0, 0).walkable,
      "the never-sized grid got the threshold marks")
msg = error_of(ValueError, fresh2.apply_threshold, mcrfpy.HeightMap((5, 5)), 0.0, 1.0)
check(msg is not None and "5x5" in msg and "12x8" in msg,
      "once sized, a different map raises: %r" % msg)
check(fresh2.grid_size == (12, 8), "and the grid keeps its size")
doc = mcrfpy.Viewport3D.apply_threshold.__doc__
check("never" in doc and "sets grid_size" in doc and "raises ValueError" in doc,
      "the apply_threshold docstring states the never-sized rule")

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
