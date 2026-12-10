"""#625: apply_terrain_colors raises on a colour map whose size differs from the terrain.

Before: MeshLayer::applyColorMap returned early on a size mismatch (and before
build_terrain), so the call returned None and the terrain kept its old colours. The
binding now raises ValueError naming WHICH map is wrong, both sizes and the fix (same
style as #638), from Viewport3D.apply_terrain_colors and MeshLayer.apply_terrain_colors
alike; before build_terrain it raises too.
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


def maps(size):
    return tuple(mcrfpy.HeightMap(size, fill=0.5) for _ in range(3))


vp = mcrfpy.Viewport3D(pos=(0, 0), size=(160, 120))

# --- before build_terrain -----------------------------------------------------------
empty = vp.add_layer("empty")
msg = error_of(ValueError, vp.apply_terrain_colors, "empty", *maps((8, 8)))
check(msg is not None and "build_terrain" in msg, "before build_terrain raises, naming build_terrain: %r" % msg)
msg = error_of(ValueError, empty.apply_terrain_colors, *maps((8, 8)))
check(msg is not None, "MeshLayer.apply_terrain_colors before build_terrain raises")
msg = error_of(ValueError, vp.apply_terrain_colors, "missing", *maps((8, 8)))
check(msg is not None and "missing" in msg, "an unknown layer name raises: %r" % msg)

# --- each wrong-sized map raises, naming itself ----------------------------------
ground = vp.add_layer("ground")
vp.build_terrain("ground", mcrfpy.HeightMap((160, 160)), y_scale=1.0, cell_size=1.0)
for i, name in enumerate(("r_map", "g_map", "b_map")):
    args = list(maps((160, 160)))
    args[i] = mcrfpy.HeightMap((161, 161), fill=0.5)
    for label, fn in (("Viewport3D", lambda *a: vp.apply_terrain_colors("ground", *a)),
                      ("MeshLayer", ground.apply_terrain_colors)):
        msg = error_of(ValueError, fn, *args)
        check(msg is not None, "%s: a 161x161 %s on 160x160 terrain raises ValueError" % (label, name))
        if msg:
            check(msg.startswith(name), "%s: the message names %s first: %r" % (label, name, msg))
            check("161x161" in msg and "160x160" in msg, "%s: both sizes are named: %r" % (label, msg))
            check("copy_from" in msg, "%s: the message suggests the fix: %r" % (label, msg))

# Non-square: width and depth are not confused
msg = error_of(ValueError, ground.apply_terrain_colors,
               mcrfpy.HeightMap((160, 80)), *maps((160, 160))[1:])
check(msg is not None and "160x80" in msg, "a 160x80 r_map names 160x80: %r" % msg)

# --- correct sizes still work ----------------------------------------------------------
check(vp.apply_terrain_colors("ground", *maps((160, 160))) is None, "matching maps: returns None")
check(ground.apply_terrain_colors(*maps((160, 160))) is None, "MeshLayer form: matching maps work")

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
