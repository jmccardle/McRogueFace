"""The "Testing 3D" example of docs/3D_SYSTEM_GUIDE.md, run as a test.

The guide shows region `example` of this file (guide_3d_sync_test.py checks that, character
for character). It is a complete headless test: build a 3D scene, take a screenshot, read
pixels back, exit with the verdict.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "regression"))

# region: example
import sys

import mcrfpy
from mcrfpy import automation
from _png import read_png        # tests/regression/_png.py: a stdlib-only PNG reader

scene = mcrfpy.Scene("check")
mcrfpy.current_scene = scene
vp = mcrfpy.Viewport3D(pos=(0, 0), size=(160, 120), render_resolution=(160, 120),
                       bg_color=(0, 0, 0))
scene.children.append(vp)
vp.camera_pos = (0.0, 0.0, 5.0)
vp.camera_target = (0.0, 0.0, 0.0)
# Exact colours: no dither, no lighting (white ambient, black light).
vp.enable_dither = False
vp.light_color = (0, 0, 0)
vp.ambient_color = (255, 255, 255)
vp.add_mesh("props", mcrfpy.Model3D.cube(2.0, color=(255, 0, 0)), pos=(0.0, 0.0, 0.0))

# The screenshot draws the scene now, 3D included, headless or not; no step() needed.
automation.screenshot("cube.png")
w, h, channels, pixels = read_png("cube.png")


def pixel(x, y):
    i = (y * w + x) * channels
    return tuple(pixels[i:i + 3])


ok = pixel(80, 60) == (255, 0, 0) and pixel(2, 2) == (0, 0, 0)
print("PASS" if ok else f"FAIL: centre {pixel(80, 60)}, corner {pixel(2, 2)}")
sys.exit(0 if ok else 1)
# endregion
