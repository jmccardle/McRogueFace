"""Viewport3D.near_clip / far_clip (#607): properties, kwargs, validation, animate()."""
import math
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
    except Exception as e:  # wrong type
        errors.append(f"{msg}: raised {type(e).__name__}, expected {exc.__name__}")
        return
    errors.append(f"{msg}: did not raise")


# defaults are unchanged
vp = mcrfpy.Viewport3D()
check(abs(vp.near_clip - 0.1) < 1e-6, f"default near_clip {vp.near_clip}")
check(vp.far_clip == 100.0, f"default far_clip {vp.far_clip}")

# setters
vp.far_clip = 400
check(vp.far_clip == 400.0, "far_clip setter")
vp.near_clip = 0.5
check(vp.near_clip == 0.5, "near_clip setter")

# kwargs
vp2 = mcrfpy.Viewport3D(near_clip=0.25, far_clip=500.0)
check(vp2.near_clip == 0.25 and vp2.far_clip == 500.0, "ctor kwargs")
check(vp2.fov == 60.0, "fov unaffected")
vp3 = mcrfpy.Viewport3D(far_clip=300.0)
check(abs(vp3.near_clip - 0.1) < 1e-6 and vp3.far_clip == 300.0, "far_clip kwarg alone")

# validation
raises(ValueError, lambda: setattr(vp, "near_clip", 0), "near_clip = 0")
raises(ValueError, lambda: setattr(vp, "near_clip", -1.0), "near_clip < 0")
raises(ValueError, lambda: setattr(vp, "near_clip", 400.0), "near_clip == far_clip")
raises(ValueError, lambda: setattr(vp, "near_clip", 1000.0), "near_clip > far_clip")
raises(ValueError, lambda: setattr(vp, "far_clip", 0.5), "far_clip == near_clip")
raises(ValueError, lambda: setattr(vp, "far_clip", 0.1), "far_clip < near_clip")
raises(ValueError, lambda: setattr(vp, "far_clip", float("nan")), "far_clip nan")
raises(ValueError, lambda: setattr(vp, "far_clip", float("inf")), "far_clip inf")
raises(ValueError, lambda: setattr(vp, "near_clip", float("nan")), "near_clip nan")
raises(TypeError, lambda: setattr(vp, "far_clip", "far"), "far_clip str")
raises(ValueError, lambda: mcrfpy.Viewport3D(near_clip=5.0, far_clip=1.0), "ctor near > far")
raises(ValueError, lambda: mcrfpy.Viewport3D(near_clip=0.0), "ctor near = 0")
raises(ValueError, lambda: mcrfpy.Viewport3D(far_clip=float("inf")), "ctor far inf")
raises(ValueError, lambda: mcrfpy.Viewport3D(far_clip=0.05), "ctor far below default near")
check(vp.near_clip == 0.5 and vp.far_clip == 400.0, "failed sets leave values unchanged")

# fog_far beyond far_clip stays legal
vp.fog_far = 900.0
check(vp.fog_far == 900.0, "fog_far > far_clip legal")

# animate
vp = mcrfpy.Viewport3D()
vp.animate("far_clip", 500.0, 1.0, "linear")
mcrfpy.step(0.5)
mid = vp.far_clip
check(100.0 < mid < 500.0, f"far_clip animating, mid={mid}")
for _ in range(4):
    mcrfpy.step(0.5)
check(abs(vp.far_clip - 500.0) < 1e-3, f"far_clip landed at {vp.far_clip}")
vp.animate("near_clip", 2.0, 1.0, "linear")
mcrfpy.step(0.5)
mid = vp.near_clip
check(0.1 < mid < 2.0, f"near_clip animating, mid={mid}")
for _ in range(4):
    mcrfpy.step(0.5)
check(abs(vp.near_clip - 2.0) < 1e-3, f"near_clip landed at {vp.near_clip}")

if errors:
    for e in errors:
        print("FAIL:", e)
    sys.exit(1)
print("PASS")
sys.exit(0)
