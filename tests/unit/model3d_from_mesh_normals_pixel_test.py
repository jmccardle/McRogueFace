"""#656 / #621: Model3D.from_mesh normals= are what the lighting uses.

Camera at (0, 0, 10) looking at the origin, light travelling toward -z (so a normal of +z
faces the light and is fully lit; -z is dark), no ambient. A quad in the z = 0 plane faces the
camera whatever normals it is given.
"""
import os
import sys

import mcrfpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _vp3d_pixels import make_viewport, shot, px, check  # noqa: E402

M = mcrfpy.Model3D
LIGHT = dict(light_dir=(0, 0, -1), light_color=(255, 255, 255), ambient_color=(0, 0, 0))
QUAD_V = [(-2, -2, 0), (2, -2, 0), (2, 2, 0), (-2, 2, 0)]
n = [0]


def centre(**kw):
    n[0] += 1
    vp = make_viewport("nm%d" % n[0], (0, 0, 10), (0, 0, 0), **LIGHT)
    vp.add_mesh("m", M.from_mesh(QUAD_V, [(0, 1, 2, 3)], **kw), (0, 0, 0))
    return px(shot(), 80, 60)


base = centre()
check(base[0] > 200, "computed flat normal faces the light: %s" % (base,))
toward = centre(normals=[(0, 0, 1)] * 4)
away = centre(normals=[(0, 0, -1)] * 4)
check(toward[0] > 200, "normals toward the light: lit %s" % (toward,))
check(away[0] < 20, "normals away from the light override the face normal: dark %s" % (away,))
side = centre(normals=[(1, 0, 0)] * 4)
check(side[0] < 20, "normals perpendicular to the light: dark %s" % (side,))
unnormalized = centre(normals=[(0, 0, 5)] * 4)
check(unnormalized[0] > 200, "a long normal is normalized: %s" % (unnormalized,))
# Interpolated across the face: left vertices face the light, right ones face away.
n[0] += 1
vp = make_viewport("nm%d" % n[0], (0, 0, 10), (0, 0, 0), **LIGHT)
vp.add_mesh("m", M.from_mesh(QUAD_V, [(0, 1, 2, 3)],
                             normals=[(0, 0, 1), (0, 0, -1), (0, 0, -1), (0, 0, 1)]), (0, 0, 0))
img = shot()
l, r = px(img, 62, 60), px(img, 98, 60)
check(l[0] > r[0] + 80, "per-vertex normals vary across the face: left %s, right %s" % (l, r))
print("PASS")
sys.exit(0)
