"""#670 part 1: under a roof, a column's floor is the ground, not the roof.

The projection took each column's topmost solid voxel with air (or the grid top) above it as
the floor. A room whose roof is the grid's top layer projected the roof as its floor: every
interior cell had height 5 and was not walkable (the roof has no headroom). A column's floor
is now the highest STANDING surface -- a solid voxel with `headroom` air voxels above it,
inside the grid -- at or below the projection's `reference` height (default: no limit).
"""
import math
import sys

import mcrfpy

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)


def room(height, roof_y):
    """An 8x8 room: floor at y=0, walls round the edge up to the roof, roof at roof_y."""
    vg = mcrfpy.VoxelGrid((8, height, 8), cell_size=1.0)
    stone = vg.add_material("stone", (128, 128, 128))
    vg.fill_box((0, 0, 0), (7, 0, 7), stone)            # floor
    vg.fill_box((0, 1, 0), (7, roof_y, 0), stone)       # walls
    vg.fill_box((0, 1, 7), (7, roof_y, 7), stone)
    vg.fill_box((0, 1, 0), (0, roof_y, 7), stone)
    vg.fill_box((7, 1, 0), (7, roof_y, 7), stone)
    vg.fill_box((0, roof_y, 0), (7, roof_y, 7), stone)  # roof
    return vg


def viewport(vg, **kw):
    vp = mcrfpy.Viewport3D(pos=(0, 0), size=(64, 64))
    vp.grid_size = (8, 8)
    vp.project_voxel_to_nav(vg, **kw)
    return vp


# --- a 5-high room whose roof is the grid's top layer: the default finds the ground --------
vg = room(height=5, roof_y=4)
vp = viewport(vg)
interior = [(x, z) for x in range(1, 7) for z in range(1, 7)]
check(all(vp.at(x, z).walkable for x, z in interior),
      f"roofed interior walkable: {[(x, z) for x, z in interior if not vp.at(x, z).walkable]}")
check(all(math.isclose(vp.at(x, z).height, 1.0) for x, z in interior),
      f"interior height is the ground's top (1.0), got {vp.at(3, 3).height}")
check(vg.project_column(3, 3) == {"height": 1.0, "walkable": True, "transparent": True,
                                  "path_cost": 1.0}, f"project_column: {vg.project_column(3, 3)}")
check(not vp.at(0, 3).walkable, "a wall column (solid to the roof) is not walkable")
check(not vp.at(0, 3).transparent, "a wall blocks sight")
vp.compute_fov((1, 1), radius=20)
check(all(vp.is_in_fov(x, z) for x, z in interior), "FOV sees across the whole roofed room")

# --- the same room with sky above the roof: the roof is a standing surface too -----------
vg = room(height=8, roof_y=4)
top = viewport(vg)                                    # no reference: the highest floor, the roof
check(all(top.at(x, z).walkable and math.isclose(top.at(x, z).height, 5.0) for x, z in interior),
      f"default: the roof top (5.0) is the floor, got {top.at(3, 3).height}")
inside = viewport(vg, reference=1.0)                  # standing on the ground: the ground
check(all(inside.at(x, z).walkable and math.isclose(inside.at(x, z).height, 1.0)
          for x, z in interior), f"reference=1.0: the ground, got {inside.at(3, 3).height}")
check(not inside.at(0, 3).walkable and not inside.at(0, 3).transparent,
      "reference=1.0: the wall is a wall, not the roof walkway")
inside.compute_fov((1, 1), radius=20)
check(all(inside.is_in_fov(x, z) for x, z in interior), "reference=1.0: FOV sees across the room")
check(vg.project_column(3, 3, reference=1.0)["height"] == 1.0, "project_column(reference=1.0)")
check(vg.project_column(3, 3)["height"] == 5.0, "project_column() default: the roof")
# a reference of the height the projection reported finds the same floor (round trip)
check(viewport(vg, reference=inside.at(3, 3).height).at(3, 3).height == inside.at(3, 3).height,
      "a reported height used as the reference selects the same floor")

# --- a NaN reference is an error, not a silent choice ---------------------------------------
for call in (lambda: vg.project_column(3, 3, reference=float("nan")),
             lambda: viewport(vg, reference=float("nan"))):
    try:
        call()
        failures.append("reference=nan must raise ValueError")
    except ValueError as e:
        check("reference" in str(e), f"error names the argument: {e}")

if failures:
    for f in failures:
        print("FAIL:", f)
    sys.exit(1)
print("PASS")
sys.exit(0)
