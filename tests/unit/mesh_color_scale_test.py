"""add_mesh color and tuple scale (#609); Model3D primitive color."""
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
        errors.append(f"{msg}: raised {type(e).__name__}, expected {exc}")
        return
    errors.append(f"{msg}: did not raise")


vp = mcrfpy.Viewport3D()
cube = mcrfpy.Model3D.cube(1.0)

# existing call shapes still work; each returns a handle to a distinct instance (#620)
i0 = vp.add_mesh("rocks", cube, (0, 0, 0))
i1 = vp.add_mesh("rocks", cube, (1, 0, 0), 30.0, 2.0)
i2 = vp.add_mesh("rocks", cube, (1, 0, 0), rotation=30.0, scale=2.0)
check(len({i0.id, i1.id, i2.id}) == 3 and vp.layer("rocks").mesh_count == 3, f"instances {(i0, i1, i2)}")
check(i1.rotation == 30.0 and i1.scale == (2.0, 2.0, 2.0), "positional rotation/scale applied")

# new forms
vp.add_mesh("rocks", cube, (0, 0, 0), scale=(1.0, 2.0, 3.0))
vp.add_mesh("rocks", cube, (0, 0, 0), scale=[1, 2, 3])
vp.add_mesh("rocks", cube, (0, 0, 0), color=mcrfpy.Color(255, 0, 0))
vp.add_mesh("rocks", cube, (0, 0, 0), color=(0, 128, 255))
vp.add_mesh("rocks", cube, (0, 0, 0), color="red")
vp.add_mesh("rocks", cube, (0, 0, 0), color=None)
vp.add_mesh("rocks", cube, (0, 0, 0), 10.0, (2, 1, 2), mcrfpy.Color(1, 2, 3, 4))

# errors
raises(TypeError, lambda: vp.add_mesh("r", cube, (0, 0, 0), scale="big"), "scale str")
raises(ValueError, lambda: vp.add_mesh("r", cube, (0, 0, 0), scale=(1, 2)), "scale len 2")
raises(ValueError, lambda: vp.add_mesh("r", cube, (0, 0, 0), scale=(1, 2, 3, 4)), "scale len 4")
raises(ValueError, lambda: vp.add_mesh("r", cube, (0, 0, 0), scale=(1, float("nan"), 1)), "scale nan")
raises(ValueError, lambda: vp.add_mesh("r", cube, (0, 0, 0), scale=float("inf")), "scale inf")
raises(ValueError, lambda: vp.add_mesh("r", cube, (0, 0, 0), color=(300, 0, 0)), "color out of range")
raises(ValueError, lambda: vp.add_mesh("r", cube, (0, 0, 0), color="notacolour"), "color bad name")
raises((TypeError, ValueError), lambda: vp.add_mesh("r", cube, (0, 0, 0), color=5), "color int")

# primitives take color
mcrfpy.Model3D.cube(1.0, color=mcrfpy.Color(10, 20, 30))
mcrfpy.Model3D.plane(2.0, 2.0, color=(10, 20, 30))
mcrfpy.Model3D.sphere(1.0, color="blue")
raises(ValueError, lambda: mcrfpy.Model3D.cube(1.0, color=(999, 0, 0)), "cube bad color")

# docstring no longer claims uniform-only scale
doc = vp.add_mesh.__doc__
check("color" in doc and ("sx" in doc.lower() or "tuple" in doc.lower()), "docstring mentions color/tuple scale")

if errors:
    for e in errors:
        print("FAIL:", e)
    sys.exit(1)
print("PASS")
sys.exit(0)
