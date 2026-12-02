"""#586 lighting under non-uniform scale, and Model3D.sphere()'s winding.

1. Normals go through the inverse-transpose of the model matrix (u_normal_matrix), not
   mat3(u_model): under scale=(4, 1, 1) a sphere becomes an ellipsoid whose true surface
   normal at (x, y, z) is grad(x^2/16 + y^2 + z^2) ~ (x/16, y, z). With mat3(u_model) the
   shaded normal is (4 nx, ny, nz) instead, which on the visible right flank is far brighter
   under a light from +X. Each sampled pixel is compared with the analytic value from a ray
   cast through that pixel.
2. Model3D.sphere() is wound outward: lit from above (ambient 0), its top is bright and its
   bottom dark. Wound inside-out, back-face culling shows the far inner surface instead.
"""
import math
import os
import sys

import mcrfpy

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "unit"))
from _vp3d_pixels import make_viewport, shot, px, check, W, H  # noqa: E402

FOV = 60.0
CAM_Z = 10.0
SX = 4.0  # x scale


def q(v):
    v = min(max(v, 0.0), 1.0)
    return round(math.floor(v * 31.0 + 0.5) / 31.0 * 255.0)


def expected(pxx, pyy):
    """Brightness (light from +X, white, ambient 0) at pixel centre, or None if it misses."""
    t = math.tan(math.radians(FOV / 2))
    ndc_x = (pxx + 0.5) / (W / 2) - 1.0
    ndc_y = 1.0 - (pyy + 0.5) / (H / 2)
    d = (ndc_x * t * W / H, ndc_y * t, -1.0)
    o = (0.0, 0.0, CAM_Z)
    # ellipsoid x^2/SX^2 + y^2 + z^2 = 1
    a = d[0] ** 2 / SX ** 2 + d[1] ** 2 + d[2] ** 2
    b = 2 * (o[0] * d[0] / SX ** 2 + o[1] * d[1] + o[2] * d[2])
    c = o[0] ** 2 / SX ** 2 + o[1] ** 2 + o[2] ** 2 - 1
    disc = b * b - 4 * a * c
    if disc < 0:
        return None
    s = (-b - math.sqrt(disc)) / (2 * a)
    p = [o[i] + s * d[i] for i in range(3)]
    n = (p[0] / SX ** 2, p[1], p[2])
    ln = math.sqrt(sum(v * v for v in n))
    return q(max(n[0] / ln, 0.0))


sphere = mcrfpy.Model3D.sphere(1.0, segments=96, rings=48)

vp = make_viewport("nm_px", (0, 0, CAM_Z), (0, 0, 0),
                   light_dir=(-1, 0, 0), light_color=(255, 255, 255), ambient_color=(0, 0, 0))
vp.add_mesh("m", sphere, (0, 0, 0), scale=(SX, 1.0, 1.0))
img = shot()
row = H // 2
for x in (88, 96, 104, 112, 118):
    want = expected(x, row)
    got = px(img, x, row)[0]
    check(want is not None, f"pixel ({x},{row}) is on the ellipsoid")
    check(abs(got - want) <= 24,
          f"scale (4,1,1): brightness at ({x},{row}) {got} ~ analytic {want}")

# 2. sphere lit from above: top bright, bottom dark
vp2 = make_viewport("sph_px", (0, 0, 6), (0, 0, 0),
                    light_dir=(0, -1, 0), light_color=(255, 255, 255), ambient_color=(0, 0, 0))
vp2.add_mesh("s", mcrfpy.Model3D.sphere(1.5, segments=48, rings=24), (0, 0, 0))
img = shot()
top = px(img, 80, 42)
bottom = px(img, 80, 78)
check(top[0] > 120, f"sphere lit from above is bright on top: {top}")
check(bottom[0] < 20, f"sphere lit from above is dark underneath: {bottom}")
print("PASS")
sys.exit(0)
