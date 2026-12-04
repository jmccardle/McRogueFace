"""#656 (#628): a model whose geometry is far from its own origin is culled by where the
geometry is, not by where the entity's origin is.

Camera at (0, 0, 10) looking at the origin, 60 deg vertical fov, 160x120: at z = 0 the view
spans x in about +-7.7 and y in about +-5.8. The model is a 2x2 quad whose vertices sit 20 units
along +x (or +y) from its origin, so the entity's origin and the bounds centre are far apart.
"""
import os
import sys

import mcrfpy

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "unit"))
from _vp3d_pixels import make_viewport, shot, mask_bbox, W, H, check  # noqa: E402

FLAT = dict(light_color=(0, 0, 0), ambient_color=(255, 255, 255))
n = [0]


def quad_at(dx, dy):
    """A 2x2 quad in the z = 0 plane centred (dx, dy) from the model origin, facing +z."""
    return mcrfpy.Model3D.from_mesh(
        [(dx - 1, dy - 1, 0), (dx + 1, dy - 1, 0), (dx + 1, dy + 1, 0), (dx - 1, dy + 1, 0)],
        [(0, 1, 2, 3)])


def draw(model, pos):
    n[0] += 1
    vp = make_viewport("i656_%d" % n[0], (0, 0, 10), (0, 0, 0), **FLAT)
    vp.add_layer("empty")
    e = mcrfpy.Entity3D()
    vp.entities.append(e)
    e.model = model
    e.world_x, e.world_y, e.world_z = pos
    return mask_bbox(shot())[0]


# Geometry at x 19..21 from the origin; entity at x = -12.5: the quad lands at world x 6.5..8.5,
# straddling the right edge (x = 7.7). The entity origin (-12.5) is far off the left edge.
bb = draw(quad_at(20, 0), (-12.5, 0, 0))
check(bb is not None and bb[2] == W - 1, "off-centre geometry at the right edge is drawn: %s" % (bb,))

# The same off-centre quad, entity at the origin: geometry at x 19..21, nowhere near the view.
bb = draw(quad_at(20, 0), (0, 0, 0))
check(bb is None, "entity origin in view but its geometry 20 units away: nothing drawn: %s" % (bb,))

# Off-centre in y, entity far below: quad lands at world y 4.8..6.8 against the top edge (5.8).
bb = draw(quad_at(0, 20), (0, -15.2, 0))
check(bb is not None and bb[1] == 0, "off-centre geometry at the top edge is drawn: %s" % (bb,))

# Off-centre toward -x, entity far right: quad at world x -8.5..-6.5 against the left edge.
bb = draw(quad_at(-20, 0), (12.5, 0, 0))
check(bb is not None and bb[0] == 0, "off-centre geometry at the left edge is drawn: %s" % (bb,))

# Just beyond the edge: quad at world x 8.5..10.5, wholly outside the view.
bb = draw(quad_at(20, 0), (-10.5, 0, 0))
check(bb is None, "off-centre geometry just beyond the edge: nothing drawn: %s" % (bb,))
print("PASS")
sys.exit(0)
