"""#609 pixels: tinted cube is that colour; tuple scale gives the expected silhouette aspect.

Needs 3D capture in automation.screenshot() (#585 / #606)."""
import os
import sys

import mcrfpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _vp3d_pixels import make_viewport, shot, px, lit, mask_bbox, check

cube = mcrfpy.Model3D.cube(1.0)

# untinted: grey/white; tinted red: red only
vp = make_viewport("color_px", (0, 0, 0), (0, 0, 20))
vp.add_mesh("a", cube, (0, 0, 20), scale=6.0)
c = px(shot(), 80, 60)
check(lit(c) and abs(c[0] - c[1]) < 12 and abs(c[1] - c[2]) < 12, f"untinted cube is neutral: {c}")

vp2 = make_viewport("color_px2", (0, 0, 0), (0, 0, 20))
vp2.add_mesh("a", cube, (0, 0, 20), scale=6.0, color=mcrfpy.Color(255, 0, 0))
c = px(shot(), 80, 60)
check(c[0] > 100 and c[1] < 12 and c[2] < 12, f"red-tinted cube is red: {c}")

vp3 = make_viewport("color_px3", (0, 0, 0), (0, 0, 20))
vp3.add_mesh("a", cube, (0, 0, 20), scale=6.0, color=(0, 0, 255))
c = px(shot(), 80, 60)
check(c[2] > 100 and c[0] < 12 and c[1] < 12, f"blue-tinted cube is blue: {c}")

# tuple scale: wide and flat vs tall and thin
vp4 = make_viewport("scale_px", (0, 0, 0), (0, 0, 20))
vp4.add_mesh("a", cube, (0, 0, 20), scale=(8.0, 1.0, 1.0))
bb, _ = mask_bbox(shot())
w, h = bb[2] - bb[0] + 1, bb[3] - bb[1] + 1
check(w / h > 5.0, f"(8,1,1) silhouette is wide: {w}x{h}")

vp5 = make_viewport("scale_px2", (0, 0, 0), (0, 0, 20))
vp5.add_mesh("a", cube, (0, 0, 20), scale=(1.0, 6.0, 1.0))
bb, _ = mask_bbox(shot())
w, h = bb[2] - bb[0] + 1, bb[3] - bb[1] + 1
check(h / w > 3.5, f"(1,6,1) silhouette is tall: {w}x{h}")
print("PASS")
sys.exit(0)
