"""Regression test for #641 - billboards were not depth-sorted.

Viewport3D::renderBillboards drew billboards in insertion order with depth writes off, so a
far billboard added after a near one painted over it. They must draw back to front by
distance from the camera, whatever order they were added in -- without reordering the
Python-visible list (get_billboard(i) / billboard_count()).

Two opaque solid billboards overlap at the screen centre: NEAR (red, scale 1, z=+5) and
FAR (blue, larger so it surrounds the near one, z=-5), camera at z=+10 looking at the origin.
The pixel at the centre must be red in either insertion order, from either side.
"""
import os
import sys

import mcrfpy

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "unit"))
from _vp3d_pixels import make_viewport, shot, px, check  # noqa: E402


def solid(r, g, b):
    return mcrfpy.Texture.from_bytes(bytes((r, g, b, 255)) * 4, 2, 2, 2, 2)


def dominant(c):
    r, g, b = c
    if r > 2 * max(g, b) + 20:
        return "red"
    if b > 2 * max(r, g) + 20:
        return "blue"
    return "other:%r" % (c,)


def build(name, order, cam=(0, 0, 10)):
    vp = make_viewport(name, cam, (0, 0, 0), ambient_color=(255, 255, 255),
                       light_color=(0, 0, 0))
    vp.add_layer("empty")
    near = mcrfpy.Billboard(texture=solid(255, 0, 0), pos=(0, 0, 5), scale=1.0, facing="camera")
    far = mcrfpy.Billboard(texture=solid(0, 0, 255), pos=(0, 0, -5), scale=20.0, facing="camera")
    items = {"near": near, "far": far}
    for k in order:
        vp.add_billboard(items[k])
    return vp, near, far


for order in (("near", "far"), ("far", "near")):
    vp, near, far = build("bb641_" + "_".join(order), order)
    img = shot()
    check(dominant(px(img, 80, 60)) == "red", "order %s: centre is the near (red) billboard: %s"
          % (order, px(img, 80, 60)))
    check(dominant(px(img, 20, 60)) == "blue" or dominant(px(img, 40, 60)) == "blue",
          "order %s: the far billboard is still visible around it" % (order,))
    # the list is untouched by drawing
    check(vp.billboard_count() == 2, "two billboards")
    check([vp.get_billboard(i) is (near if k == "near" else far) for i, k in enumerate(order)]
          == [True, True], "order %s: get_billboard order unchanged after drawing" % (order,))

# Camera on the other side: the sort follows the camera, not the insertion index
vp, near, far = build("bb641_flip", ("near", "far"), cam=(0, 0, -10))
c = dominant(px(shot(), 80, 60))
check(c == "blue", "camera at z=-10: the far billboard is now the nearer one (centre %s)" % c)
vp.camera_pos = (0, 0, 10)
c = dominant(px(shot(), 80, 60))
check(c == "red", "camera moved back to z=+10: red wins again (centre %s)" % c)
print("PASS")
sys.exit(0)
