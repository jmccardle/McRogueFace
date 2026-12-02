"""#586: Viewport3D.light_dir / light_color / ambient_color (API, no pixels).

The pixel side is viewport3d_lighting_pixel_test.py.
"""
import math
import sys

import mcrfpy

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def close3(a, b, eps=1e-5):
    return len(a) == 3 and all(abs(x - y) < eps for x, y in zip(a, b))


def raises(exc, fn):
    try:
        fn()
    except exc:
        return True
    except Exception as e:  # wrong exception type
        print("    (raised %r)" % (e,))
        return False
    return False


def setter(vp, name, value):
    return lambda: setattr(vp, name, value)


# --- defaults: the values the shaders were hard-coded to before #586 ---
vp = mcrfpy.Viewport3D()
n = math.sqrt(0.5 * 0.5 + 0.7 * 0.7 + 0.5 * 0.5)
default_dir = (0.5 / n, -0.7 / n, 0.5 / n)
check(isinstance(vp.light_dir, tuple), f"light_dir is a tuple: {vp.light_dir!r}")
check(close3(vp.light_dir, default_dir), f"default light_dir is normalize(0.5,-0.7,0.5): {vp.light_dir}")
check(vp.light_color == mcrfpy.Color(255, 255, 255), f"default light_color white: {vp.light_color}")
# The ambient term is exactly 0.3 internally; as a Color it reads back rounded (76.5 -> 77).
check(vp.ambient_color == mcrfpy.Color(77, 77, 77), f"default ambient_color reads (77,77,77): {vp.ambient_color}")

# --- light_dir: normalised on set ---
vp.light_dir = (0, -10, 0)
check(close3(vp.light_dir, (0.0, -1.0, 0.0)), f"light_dir normalised: {vp.light_dir}")
vp.light_dir = [3, 0, 4]
check(close3(vp.light_dir, (0.6, 0.0, 0.8)), f"light_dir from a list: {vp.light_dir}")
vp.light_dir = (1e-30, 0, 0)  # tiny but nonzero: still a direction
check(close3(vp.light_dir, (1.0, 0.0, 0.0)), f"tiny nonzero light_dir normalises: {vp.light_dir}")

# --- light_dir: invalid values raise and leave the old value ---
before = vp.light_dir
check(raises(ValueError, setter(vp, "light_dir", (0, 0, 0))), "zero light_dir raises ValueError")
check(raises(ValueError, setter(vp, "light_dir", (float("nan"), 1, 0))), "NaN light_dir raises ValueError")
check(raises(ValueError, setter(vp, "light_dir", (float("inf"), 1, 0))), "inf light_dir raises ValueError")
check(raises(TypeError, setter(vp, "light_dir", (1, 2))), "2-tuple light_dir raises TypeError")
check(raises(TypeError, setter(vp, "light_dir", "down")), "str light_dir raises TypeError")
check(raises(TypeError, setter(vp, "light_dir", ("a", 1, 2))), "non-number element raises TypeError")
check(vp.light_dir == before, f"failed sets left light_dir unchanged: {vp.light_dir}")

# --- colours: every Color form PyColor::to_color takes ---
vp.light_color = (255, 128, 0)
check(vp.light_color == mcrfpy.Color(255, 128, 0), f"light_color tuple: {vp.light_color}")
vp.light_color = "red"
check(vp.light_color == mcrfpy.Color(255, 0, 0), f"light_color name: {vp.light_color}")
vp.ambient_color = mcrfpy.Color(10, 20, 30)
check(vp.ambient_color == mcrfpy.Color(10, 20, 30), f"ambient_color Color: {vp.ambient_color}")
vp.ambient_color = (10, 20, 30, 7)
check(vp.ambient_color.a == 255, f"alpha is ignored and reads 255: {vp.ambient_color}")
check(raises((TypeError, ValueError), setter(vp, "light_color", 5)), "int light_color raises (as Color(5) does)")
check(raises((TypeError, ValueError), setter(vp, "ambient_color", (300, 0, 0))), "out-of-range ambient raises")
check(raises(TypeError, setter(vp, "ambient_color", None)), "None ambient raises TypeError")

# --- constructor kwargs ---
vp2 = mcrfpy.Viewport3D(light_dir=(0, 0, -2), light_color=(200, 100, 50), ambient_color="black")
check(close3(vp2.light_dir, (0.0, 0.0, -1.0)), f"ctor light_dir: {vp2.light_dir}")
check(vp2.light_color == mcrfpy.Color(200, 100, 50), f"ctor light_color: {vp2.light_color}")
check(vp2.ambient_color == mcrfpy.Color(0, 0, 0), f"ctor ambient_color: {vp2.ambient_color}")
check(raises(ValueError, lambda: mcrfpy.Viewport3D(light_dir=(0, 0, 0))), "ctor zero light_dir raises")
check(raises(TypeError, lambda: mcrfpy.Viewport3D(light_color=1.5)), "ctor bad light_color raises")

# --- colours animate (Color animation path); light_dir is not animatable ---
vp3 = mcrfpy.Viewport3D()
vp3.light_color = (0, 0, 0)
vp3.animate("light_color", (200, 100, 0, 255), 1.0, mcrfpy.Easing.LINEAR)
vp3.animate("ambient_color", (0, 0, 0, 255), 1.0, mcrfpy.Easing.LINEAR)
for _ in range(3):
    mcrfpy.step(0.5)
check(vp3.light_color == mcrfpy.Color(200, 100, 0), f"light_color animated to target: {vp3.light_color}")
check(vp3.ambient_color == mcrfpy.Color(0, 0, 0), f"ambient_color animated to target: {vp3.ambient_color}")

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
