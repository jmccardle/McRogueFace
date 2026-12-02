"""pitch / roll on Entity3D, VoxelGrid and add_mesh (#610)."""
import sys

import mcrfpy

errors = []


def check(cond, msg):
    if not cond:
        errors.append(msg)


def raises(exc, fn, msg):
    try:
        fn()
    except exc:
        return
    except Exception as e:
        errors.append(f"{msg}: raised {type(e).__name__}, expected {exc.__name__}")
        return
    errors.append(f"{msg}: did not raise")


def near(a, b, tol=1e-3):
    return abs(a - b) <= tol


vp = mcrfpy.Viewport3D()
vp.set_grid_size(16, 16)

# ---- Entity3D ----
e = mcrfpy.Entity3D(pos=(1, 1))
check(e.pitch == 0.0 and e.roll == 0.0 and e.rotation == 0.0, "entity defaults")
e.pitch = 15.0
e.roll = -20.5
check(near(e.pitch, 15.0) and near(e.roll, -20.5), "entity setters")
check(e.rotation == 0.0, "rotation untouched by pitch/roll")
e2 = mcrfpy.Entity3D(pos=(2, 2), rotation=30.0, pitch=10.0, roll=5.0)
check(near(e2.rotation, 30.0) and near(e2.pitch, 10.0) and near(e2.roll, 5.0), "entity kwargs")
raises(TypeError, lambda: setattr(e, "pitch", "up"), "entity pitch str")
raises(TypeError, lambda: setattr(e, "roll", None), "entity roll None")
raises(ValueError, lambda: setattr(e, "pitch", float("nan")), "entity pitch nan")
raises(ValueError, lambda: mcrfpy.Entity3D(pos=(0, 0), roll=float("inf")), "entity ctor roll inf")
check("pitch=15.0" in repr(e) and "roll=-20.5" in repr(e), "repr shows pitch and roll: %r" % repr(e))

vp.entities.append(e)
vp.entities.append(e2)
e.animate("pitch", 40.0, 1.0, "linear")
e.animate("roll", -60.0, 1.0, "linear")
mcrfpy.step(0.5)
check(0.0 < e.pitch < 40.0 and -60.0 < e.roll < 0.0, f"entity animating {e.pitch} {e.roll}")
for _ in range(4):
    mcrfpy.step(0.5)
check(near(e.pitch, 40.0, 0.05) and near(e.roll, -60.0, 0.05), f"entity landed {e.pitch} {e.roll}")

# ---- VoxelGrid ----
vg = mcrfpy.VoxelGrid((2, 2, 2), cell_size=1.0)
check(vg.pitch == 0.0 and vg.roll == 0.0, "voxel defaults")
vg.pitch = 12.0
vg.roll = 7.0
check(near(vg.pitch, 12.0) and near(vg.roll, 7.0) and vg.rotation == 0.0, "voxel setters")
vg2 = mcrfpy.VoxelGrid((2, 2, 2), cell_size=1.0, pitch=3.0, roll=4.0)
check(near(vg2.pitch, 3.0) and near(vg2.roll, 4.0), "voxel kwargs")
raises(TypeError, lambda: setattr(vg, "pitch", "x"), "voxel pitch str")
raises(ValueError, lambda: setattr(vg, "roll", float("nan")), "voxel roll nan")
vp.add_voxel_layer(vg)
# VoxelGrid is not animatable (no animate(); rotation/offset are not either): plain properties only
check(not hasattr(vg, "animate"), "VoxelGrid has no animate()")

# ---- add_mesh ----
cube = mcrfpy.Model3D.cube(1.0)
vp.add_mesh("m", cube, (0, 0, 0), rotation=10.0, pitch=20.0, roll=30.0)
vp.add_mesh("m", cube, (0, 0, 0), pitch=20.0)
vp.add_mesh("m", cube, (0, 0, 0), roll=30.0, scale=(1, 2, 3))
raises(ValueError, lambda: vp.add_mesh("m", cube, (0, 0, 0), pitch=float("nan")), "mesh pitch nan")
raises(TypeError, lambda: vp.add_mesh("m", cube, (0, 0, 0), roll="x"), "mesh roll str")

if errors:
    for m in errors:
        print("FAIL:", m)
    sys.exit(1)
print("PASS")
sys.exit(0)
