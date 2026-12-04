"""Regression test for #616: a Viewport3D with no mesh/voxel layer drew a built-in spinning
debug cube at the world origin, even when it had entities or billboards.

Expected: a viewport draws only what was put in it. An empty viewport is exactly bg_color,
and an entity-only viewport shows the entity and nothing at the origin.

Needs 3D capture in automation.screenshot() (#585 / #606).
"""
import os
import sys

import mcrfpy

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "unit"))
from _vp3d_pixels import make_viewport, shot, px, check, W, H  # noqa: E402

BG = (40, 60, 90)
FLAT = dict(light_color=(0, 0, 0), ambient_color=(255, 255, 255))


def bg_viewport(name):
    # The camera looks straight at the origin, where the debug cube used to spin.
    vp = make_viewport(name, (0.0, 0.0, 6.0), (0.0, 0.0, 0.0), **FLAT)
    vp.bg_color = BG
    return vp


def off_bg(img):
    return [(x, y) for y in range(H) for x in range(W) if px(img, x, y) != BG]


# --- 1. An empty viewport is exactly bg_color, on two consecutive frames ---
bg_viewport("e616_empty")
for frame in (1, 2):
    bad = off_bg(shot())
    check(not bad, f"empty viewport, frame {frame}: every pixel is bg_color "
                   f"({len(bad)} differ, first {bad[:3]})")

# --- 2. An entity-only viewport shows the entity and nothing at the origin ---
vp = bg_viewport("e616_entity")
e = mcrfpy.Entity3D(pos=(2, 0), color=(255, 0, 0))  # stands at world x = 2.5, right of centre
e.model = mcrfpy.Model3D.cube(1.0)  # #655: no model draws nothing
vp.entities.append(e)
img = shot()
centre = px(img, W // 2, H // 2)
check(centre == BG, f"entity-only viewport: the origin (centre pixel) is bg_color, got {centre}")
bad = off_bg(img)
check(bad, "entity-only viewport: the entity is drawn")
check(all(x > W // 2 + 10 for x, _ in bad),
      f"entity-only viewport: every non-background pixel is the entity's, right of centre "
      f"(leftmost x = {min(x for x, _ in bad)})")
red = [p for p in bad if px(img, *p)[0] > 200 and px(img, *p)[1] < 40]
check(len(red) * 2 > len(bad), f"entity-only viewport: what is drawn is the red entity "
                               f"({len(red)} of {len(bad)} pixels red)")

# --- 3. A billboard-only viewport: the same ---
vp = bg_viewport("e616_billboard")
bb = mcrfpy.Billboard(pos=(2.5, 0.0, 0.0), scale=1.0, facing="camera")
vp.add_billboard(bb)
img = shot()
check(px(img, W // 2, H // 2) == BG, "billboard-only viewport: the origin is bg_color")
bad = off_bg(img)
check(bad and all(x > W // 2 + 10 for x, _ in bad),
      "billboard-only viewport: only the billboard, right of centre, is drawn")

print("PASS")
sys.exit(0)
