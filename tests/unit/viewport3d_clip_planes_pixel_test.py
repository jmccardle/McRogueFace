"""#607 pixels: geometry at 150 units is absent by default and visible with far_clip=400.

Needs 3D capture in automation.screenshot() (#585 / #606)."""
import os
import sys

import mcrfpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _vp3d_pixels import make_viewport, shot, px, lit, check

vp = make_viewport("clip_px", (0, 2, 0), (0, 2, 150))
vp.add_mesh("far", mcrfpy.Model3D.cube(1.0), (0, 2, 150), scale=30.0)

c = px(shot(), 80, 60)
check(not lit(c), f"default far_clip: cube at 150 units is clipped, centre {c}")

vp.far_clip = 400.0
c = px(shot(), 80, 60)
check(lit(c), f"far_clip=400: cube at 150 units is visible, centre {c}")

vp.far_clip = 100.0
c = px(shot(), 80, 60)
check(not lit(c), f"far_clip back to 100: clipped again, centre {c}")
print("PASS")
sys.exit(0)
