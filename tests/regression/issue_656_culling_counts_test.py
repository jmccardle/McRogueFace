"""#656: frustum culling itself is pinned, not just its pixels.

The #656 bounds test passes whether or not culling runs: geometry wholly
off-screen rasterizes to nothing either way. These counts are the only
observable that distinguishes them: an entity far outside the frustum must
be bounds-tested and culled, and the same entity in view must be tested
and drawn. If culling stopped, the off-screen case would report 0 culled.

Uses Viewport3D._debug_cull_stats(), the last rendered frame's
(considered, culled) entity counts. Billboard culling is not counted.
"""
import os
import sys

import mcrfpy

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "unit"))
from _vp3d_pixels import make_viewport, shot, mask_bbox, check  # noqa: E402

FLAT = dict(light_color=(0, 0, 0), ambient_color=(255, 255, 255))
cube = mcrfpy.Model3D.cube(2.0)


def scene(name, pos):
    vp = make_viewport(name, (0, 0, 10), (0, 0, 0), **FLAT)
    vp.add_layer("empty")
    e = mcrfpy.Entity3D()
    vp.entities.append(e)
    e.model = cube
    e.world_x, e.world_y, e.world_z = pos
    return vp


# Far outside the frustum: bounds-tested once, culled once, nothing drawn.
vp = scene("cull_off", (50, 0, 0))
bb, _ = mask_bbox(shot())
check(bb is None, "off-screen cube draws nothing: %s" % (bb,))
check(vp._debug_cull_stats() == (1, 1),
      "off-screen cube is tested and culled: %s" % (vp._debug_cull_stats(),))

# The same cube in view: tested once, culled never, and pixels prove the frame rendered.
vp = scene("cull_on", (0, 0, 0))
bb, _ = mask_bbox(shot())
check(bb is not None, "in-view cube draws: %s" % (bb,))
check(vp._debug_cull_stats() == (1, 0),
      "in-view cube is tested and drawn: %s" % (vp._debug_cull_stats(),))
print("PASS")
sys.exit(0)
