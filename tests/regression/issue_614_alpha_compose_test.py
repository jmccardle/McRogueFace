"""#614 follow-up: translucency in a Viewport3D composites exactly once.

The viewport's framebuffer holds premultiplied colour; every 3D pass blends "over" with
(ONE, ONE_MINUS_SRC_ALPHA) and the blit composites with the premultiplied blend, so a
half-transparent red over white reads (255, 127, 127) whatever the viewport's background:
- billboard opacity 0.5 over a transparent bg, over a white Frame (it used to read darker:
  the billboard pass and the straight-alpha blit both applied alpha);
- the same billboard over an opaque white bg;
- the same, the viewport inside a cache_subtree Frame (premultiplied cache, #562);
- viewport opacity 0.5 (opaque red bg) over white;
- a half-transparent entity colour over the viewport's own opaque bg, and over a transparent
  bg showing a red Frame behind.

Needs 3D capture in automation.screenshot() (#585 / #606).
"""
import os
import sys

import mcrfpy
from mcrfpy import automation

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "unit"))
from _vp3d_pixels import shot, px, check  # noqa: E402

FLAT = dict(light_color=(0, 0, 0), ambient_color=(255, 255, 255))
RED = mcrfpy.Texture.from_bytes(bytes([255, 0, 0, 255]) * 256, 16, 16, 16, 16)


def near(a, b, tol=3):
    return all(abs(x - y) <= tol for x, y in zip(a, b))


def setup(name, bg, under=(255, 255, 255), cached=False):
    scene = mcrfpy.Scene(name)
    back = mcrfpy.Frame(pos=(0, 0), size=(160, 120), fill_color=under)
    vp = mcrfpy.Viewport3D(pos=(0, 0), size=(160, 120), render_resolution=(160, 120), fov=60.0,
                           camera_pos=(0, 0, 5), camera_target=(0, 0, 0), bg_color=bg,
                           enable_fog=False, enable_vertex_snap=False, enable_dither=False,
                           **FLAT)
    vp.add_layer("empty")
    if cached:
        back.cache_subtree = True
        back.children.append(vp)
        scene.children.append(back)
    else:
        scene.children.append(back)
        scene.children.append(vp)
    scene.activate()
    return vp


def billboard(vp, opacity):
    bb = mcrfpy.Billboard(texture=RED, sprite_index=0, pos=(0, 0, 0), scale=2.0,
                          facing="camera", opacity=opacity)
    vp.add_billboard(bb)
    return bb


HALF_RED_ON_WHITE = (255, 127, 127)

vp = setup("a1", (0, 0, 0, 0))
billboard(vp, 0.5)
img = shot()
c = px(img, 80, 60)
check(near(c, HALF_RED_ON_WHITE), f"billboard 0.5, transparent bg, over white: {c}")
check(px(img, 2, 2) == (255, 255, 255), f"transparent bg shows the white Frame: {px(img, 2, 2)}")

vp = setup("a2", (255, 255, 255, 255))
billboard(vp, 0.5)
c = px(shot(), 80, 60)
check(near(c, HALF_RED_ON_WHITE), f"billboard 0.5 over an opaque white bg: {c}")

vp = setup("a3", (0, 0, 0, 0), cached=True)
billboard(vp, 0.5)
c = px(shot(), 80, 60)
check(near(c, HALF_RED_ON_WHITE), f"billboard 0.5, transparent bg, in a cache_subtree Frame: {c}")

vp = setup("a4", (255, 0, 0, 255))
vp.opacity = 0.5
c = px(shot(), 80, 60)
check(near(c, HALF_RED_ON_WHITE), f"viewport opacity 0.5 (red bg) over white: {c}")

vp = setup("a5", (0, 0, 0, 255))
e = mcrfpy.Entity3D(pos=(0, 0), color=(255, 255, 255, 128))
e.model = mcrfpy.Model3D.cube(2.0)
vp.entities.append(e)
vp.camera_pos = (0.5, 0.5, 5)
vp.camera_target = (0.5, 0.5, 0)
c = px(shot(), 80, 60)
check(near(c, (128, 128, 128)), f"entity alpha 128 over the opaque black bg: {c}")

vp = setup("a6", (0, 0, 0, 0), under=(255, 0, 0))
e = mcrfpy.Entity3D(pos=(0, 0), color=(255, 255, 255, 128))
e.model = mcrfpy.Model3D.cube(2.0)
vp.entities.append(e)
vp.camera_pos = (0.5, 0.5, 5)
vp.camera_target = (0.5, 0.5, 0)
c = px(shot(), 80, 60)
check(near(c, (255, 128, 128)), f"entity alpha 128, transparent bg, over a red Frame: {c}")
print("PASS")
sys.exit(0)
