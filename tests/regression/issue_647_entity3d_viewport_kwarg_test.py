"""#647: Entity3D(viewport=vp) type-checked the viewport and then did nothing: the entity was
not in vp.entities, its viewport was None, and it never drew.

Now the constructor attaches it, through the same move as vp.entities.append().
"""
import os
import sys

import mcrfpy

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "unit"))
from _vp3d_pixels import make_viewport, shot, mask_bbox, check  # noqa: E402

vp = make_viewport("i647", (0.0, 6.0, 10.0), (0.0, 0.0, 0.0),
                   light_color=(0, 0, 0), ambient_color=(255, 255, 255))
vp.set_grid_size(4, 4)

e = mcrfpy.Entity3D(pos=(1, 1), viewport=vp)
e.model = mcrfpy.Model3D.cube(1.0)  # #655: no model draws nothing
check(len(vp.entities) == 1 and vp.entities[0] is e, "constructed entity is in vp.entities")
check(e.viewport is vp, "e.viewport is vp")
check(e.grid_pos == (1, 1), "grid position kept: %s" % (e.grid_pos,))
check(abs(e.world_x - 1.5) < 1e-6 and abs(e.world_z - 1.5) < 1e-6,
      "world position is the cell centre: %s" % (e.world_pos,))
bb, pts = mask_bbox(shot(), 40)
check(bb is not None, "the entity is drawn")


class Unit(mcrfpy.Entity3D):
    pass


u = Unit(pos=(2, 2), viewport=vp)
u.tag = "kept"
del u
got = vp.entities[1]
check(type(got) is Unit and got.tag == "kept", "a subclass instance survives (pinned by the viewport)")

try:
    mcrfpy.Entity3D(viewport=mcrfpy.Frame())
    check(False, "a non-Viewport3D raises TypeError")
except TypeError:
    check(True, "a non-Viewport3D raises TypeError")
check(len(vp.entities) == 2, "the failed constructor attached nothing")

print("PASS")
sys.exit(0)
