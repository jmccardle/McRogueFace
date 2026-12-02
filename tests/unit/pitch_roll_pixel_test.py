"""#610 pixels: a pitched / rolled box differs from the level one in the expected direction.

Convention: forward is +Z at yaw 0; positive pitch = nose up, positive roll = right side down,
seen from behind looking along forward.  Needs 3D capture in automation.screenshot() (#585 / #606)."""
import os
import sys

import mcrfpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _vp3d_pixels import make_viewport, shot, mask_bbox, check

cube = mcrfpy.Model3D.cube(1.0)


def mean_y(pts, x0, x1):
    ys = [y for x, y in pts if x0 <= x <= x1]
    return sum(ys) / len(ys)


# --- pitch: long box along +Z seen from the side (camera on +X looking -X; +Z is screen-left)
def side_box(pitch, mode):
    vp = make_viewport("pitch_px_%s" % mode, (25, 0, 0), (0, 0, 0))
    vp.add_mesh("a", cube, (0, 0, 0), scale=(1.0, 1.0, 10.0), pitch=pitch)
    return mask_bbox(shot())


bb0, pts0 = side_box(0.0, "level")
bbU, ptsU = side_box(25.0, "up")
bbD, ptsD = side_box(-25.0, "down")
h0 = bb0[3] - bb0[1]
check(bbU[3] - bbU[1] > h0 + 8, f"pitched silhouette is taller: {bbU} vs level {bb0}")
# nose (+Z) is on screen-left: positive pitch raises the left end
left_up = mean_y(ptsU, bbU[0], bbU[0] + 15)
right_up = mean_y(ptsU, bbU[2] - 15, bbU[2])
check(left_up < right_up - 5, f"pitch>0: nose end (screen-left) is higher: {left_up} vs {right_up}")
left_dn = mean_y(ptsD, bbD[0], bbD[0] + 15)
right_dn = mean_y(ptsD, bbD[2] - 15, bbD[2])
check(left_dn > right_dn + 5, f"pitch<0: nose end is lower: {left_dn} vs {right_dn}")


# --- roll: wide plank along X seen from behind (camera at -Z looking +Z; object's right = screen-right)
def rear_box(roll, mode):
    vp = make_viewport("roll_px_%s" % mode, (0, 0, -25), (0, 0, 0))
    vp.add_mesh("a", cube, (0, 0, 0), scale=(10.0, 0.5, 1.0), roll=roll)
    return mask_bbox(shot())


bb0, pts0 = rear_box(0.0, "level")
bbR, ptsR = rear_box(20.0, "right")
check(bbR[3] - bbR[1] > (bb0[3] - bb0[1]) + 8, f"rolled silhouette is taller: {bbR} vs {bb0}")
l = mean_y(ptsR, bbR[0], bbR[0] + 15)
r = mean_y(ptsR, bbR[2] - 15, bbR[2])
check(r > l + 5, f"roll>0: right side (screen-right) is lower: left {l}, right {r}")
print("PASS")
sys.exit(0)
