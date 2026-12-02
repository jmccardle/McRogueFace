"""#586 follow-up: billboards are not directionally shaded.

A billboard's colour is texture * clamp(ambient_color + light_color, 0, 1) * its opacity, so it
follows a day/night tint of the lights but does not change brightness as the camera moves
round it. It used to take the directional term, through the quad's normal: the same
billboard read 206 from one side and 74 from the other.

Needs 3D capture in automation.screenshot() (#585 / #606).
"""
import math
import os
import sys

import mcrfpy

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "unit"))
from _vp3d_pixels import make_viewport, shot, px, check  # noqa: E402


def q(v):
    v = min(max(v, 0.0), 1.0)
    return round(math.floor(v * 31.0 + 0.5) / 31.0 * 255.0)


def near(a, b, tol=2):
    return all(abs(x - y) <= tol for x, y in zip(a, b))


AMB = (60, 60, 60)
LIGHT = (100, 50, 0)
want = tuple(q((a + l) / 255.0) for a, l in zip(AMB, LIGHT))

vp = make_viewport("bb_unlit", (0, 0, 5), (0, 0, 0), light_dir=(0.3, -0.5, -1.0),
                   light_color=LIGHT, ambient_color=AMB)
vp.add_layer("empty")
bb = mcrfpy.Billboard(pos=(0, 0, 0), scale=2.0, facing="camera")
vp.add_billboard(bb)

front = px(shot(), 80, 60)
vp.camera_pos = (0, 0, -5)
back = px(shot(), 80, 60)
vp.camera_pos = (5, 0, 0)
side = px(shot(), 80, 60)
check(near(front, want), f"camera +Z: {front} == ambient + light {want}")
check(near(back, want), f"camera -Z: {back} == ambient + light {want}")
check(near(side, want), f"camera +X: {side} == ambient + light {want}")

# The sum is clamped: a bright day saturates at white, not beyond
vp.ambient_color = (200, 200, 200)
vp.light_color = (200, 200, 200)
c = px(shot(), 80, 60)
check(c == (255, 255, 255), f"ambient + light > 1 clamps to white: {c}")

# Night: the lights tint it
vp.ambient_color = (20, 20, 60)
vp.light_color = (0, 0, 0)
c = px(shot(), 80, 60)
check(near(c, (q(20 / 255), q(20 / 255), q(60 / 255))), f"night tint: {c}")
print("PASS")
sys.exit(0)
