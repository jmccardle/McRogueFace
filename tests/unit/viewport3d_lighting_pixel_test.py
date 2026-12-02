"""#586 pixels: light_dir / light_color / ambient_color reach every face of a lit cube.

A cube viewed from (4, 4, 4) shows its top (+Y), left (+Z) and right (+X) faces. The shader
lights a vertex colour c as  c * (ambient + light_color * max(dot(n, -light_dir), 0)),  then
quantises to 5 bits per channel (dither off here).

Needs 3D capture in automation.screenshot() (#585 / #606).
"""
import math
import os
import sys

import mcrfpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _vp3d_pixels import make_viewport, shot, px, check  # noqa: E402

TOP, LEFT, RIGHT = (80, 45), (68, 65), (92, 65)


def faces(vp):
    img = shot()
    return px(img, *TOP), px(img, *LEFT), px(img, *RIGHT)


def q(v):
    """Expected 8-bit channel for linear value v: the shader's 5-bit quantise, then 8 bits."""
    v = min(max(v, 0.0), 1.0)
    return round(math.floor(v * 31.0 + 0.5) / 31.0 * 255.0)


def near(a, b, tol=2):
    return all(abs(x - y) <= tol for x, y in zip(a, b))


vp = make_viewport("light_px", (4, 4, 4), (0, 0, 0))
vp.add_mesh("m", mcrfpy.Model3D.cube(2.0), (0, 0, 0), color=(128, 128, 128))

# 1. Defaults reproduce the pre-#586 hard-coded light: dir normalize(0.5,-0.7,0.5), white,
#    ambient exactly 0.3. Top gets 0.3 + 0.7/|d|; +X/+Z face away from the light (ambient only).
g = 128 / 255.0
n = math.sqrt(0.5 * 0.5 + 0.7 * 0.7 + 0.5 * 0.5)
top_e, side_e = q(g * (0.3 + 0.7 / n)), q(g * 0.3)
t, l, r = faces(vp)
check(near(t, (top_e,) * 3) and near(l, (side_e,) * 3) and near(r, (side_e,) * 3),
      f"defaults: top {t} ~ {top_e}, sides {l} {r} ~ {side_e}")
default_faces = (t, l, r)

# Setting the defaults explicitly changes nothing.
vp.light_dir = (0.5, -0.7, 0.5)
vp.light_color = (255, 255, 255)
check(faces(vp) == default_faces, "explicit default light_dir/light_color: same frame")

# 2. Flipping light_dir flips the brightness order: the top goes dark, the sides light up.
vp.light_dir = (-0.5, 0.7, -0.5)
t, l, r = faces(vp)
check(max(t) < min(max(l), max(r)), f"flipped light: top {t} darker than sides {l} {r}")
check(near(t, (side_e,) * 3), f"flipped light: top is ambient only {t} ~ {side_e}")

# 3. White ambient, black light: flat, unshaded colour on every face.
vp.light_dir = (0.5, -0.7, 0.5)
vp.light_color = (0, 0, 0)
vp.ambient_color = (255, 255, 255)
t, l, r = faces(vp)
flat = (q(g),) * 3
check(near(t, flat) and near(l, flat) and near(r, flat), f"flat: {t} {l} {r} all ~ {flat}")

# 4. Coloured light tints a white cube; no ambient leaves the unlit sides black.
vp2 = make_viewport("light_px2", (4, 4, 4), (0, 0, 0),
                    light_color=(255, 0, 0), ambient_color=(0, 0, 0))
vp2.add_mesh("m", mcrfpy.Model3D.cube(2.0), (0, 0, 0), color=(255, 255, 255))
t, l, r = faces(vp2)
check(t[0] > 150 and t[1] < 10 and t[2] < 10, f"red light: top is red {t}")
check(max(l) < 10 and max(r) < 10, f"red light, no ambient: sides black {l} {r}")

# 5. Ambient colour tints the unlit faces.
vp2.ambient_color = (0, 0, 255)
t, l, r = faces(vp2)
check(l[2] > 200 and l[0] < 10 and l[1] < 10, f"blue ambient: unlit side is blue {l}")
check(t[0] > 150 and t[2] > 200 and t[1] < 10, f"red light + blue ambient: top is magenta {t}")

print("PASS")
sys.exit(0)
