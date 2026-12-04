"""#670 part 1: in a two-storey column, the projection's reference height picks the storey.

A column's floor is the highest standing surface (a solid voxel with `headroom` air voxels
above it) whose top is at or below `reference`. The reference is in the units of the
reported height: grid-local for VoxelGrid.project_column, world Y (the grid's offset
included) for Viewport3D.project_voxel_to_nav, so a cell's reported height, or an entity's
foot height, can be passed back to select its storey. Sight is judged per storey too: a wall
on the ground storey blocks sight there and is floor (see-through) upstairs.
"""
import math
import sys

import mcrfpy

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)


W = 6
vg = mcrfpy.VoxelGrid((W, 12, W), cell_size=1.0)
stone = vg.add_material("stone", (128, 128, 128))
wood = vg.add_material("wood", (160, 110, 60), path_cost=2.0)
vg.fill_box((0, 0, 0), (W - 1, 0, W - 1), stone)      # ground floor, top at 1
vg.fill_box((0, 5, 0), (W - 1, 5, W - 1), wood)       # upper floor, top at 6 (3 air below it)
vg.fill_box((3, 1, 0), (3, 4, W - 1), stone)          # a ground-storey wall at x=3, up to the slab

# --- project_column: grid-local heights -----------------------------------------------------
pc = vg.project_column
check(pc(1, 1)["height"] == 6.0, f"default (no limit): the upper floor, got {pc(1, 1)}")
check(pc(1, 1, reference=1.0)["height"] == 1.0, "reference at the ground: the ground")
check(pc(1, 1, reference=5.99)["height"] == 1.0, "reference below the upper floor: the ground")
check(pc(1, 1, reference=6.0)["height"] == 6.0, "reference at the upper floor: the upper floor")
check(pc(1, 1, reference=1e9)["height"] == 6.0, "a reference above everything: the upper floor")
check(pc(1, 1, reference=1.0)["path_cost"] == 1.0, "ground storey: stone's cost")
check(pc(1, 1, reference=6.0)["path_cost"] == 2.0, "upper storey: wood's cost")
low = pc(1, 1, reference=0.5)
check(not low["walkable"], f"a reference below every floor finds no floor: {low}")
check(pc(1, 1, reference=float("-inf"))["walkable"] is False, "reference=-inf: no floor")
check(pc(1, 1, reference=float("inf"))["height"] == 6.0, "reference=inf: no limit")

# --- the Viewport3D projection: world heights (offset included) ---------------------------
vg.offset = (0.0, 10.0, 0.0)


def project(**kw):
    vp = mcrfpy.Viewport3D(pos=(0, 0), size=(64, 64))
    vp.grid_size = (W, W)
    vp.project_voxel_to_nav(vg, **kw)
    return vp


ground = project(reference=11.0)
upper = project(reference=16.0)
default = project()
cells = [(x, z) for x in range(W) for z in range(W) if x != 3]
check(all(ground.at(x, z).walkable and math.isclose(ground.at(x, z).height, 11.0) for x, z in cells),
      f"reference=11: the ground storey, got {ground.at(1, 1).height}")
check(all(upper.at(x, z).walkable and math.isclose(upper.at(x, z).height, 16.0) for x, z in cells),
      f"reference=16: the upper storey, got {upper.at(1, 1).height}")
check(all(default.at(x, z).height == upper.at(x, z).height for x, z in cells),
      "no reference: the highest storey")
check(project(reference=15.9).at(1, 1).height == ground.at(1, 1).height,
      "a reference just below the upper floor: the ground storey")
check(project(reference=ground.at(1, 1).height).at(1, 1).height == ground.at(1, 1).height,
      "a reported height passed back selects its own storey")

# the wall is a wall downstairs and floor upstairs
check(not ground.at(3, 2).walkable and not ground.at(3, 2).transparent,
      "ground storey: the wall blocks movement and sight")
check(upper.at(3, 2).walkable and upper.at(3, 2).transparent,
      "upper storey: the wall's column is open floor")
ground.compute_fov((0, 2), radius=20)
check(not ground.is_in_fov(5, 2), "ground storey: nothing seen through the wall")
upper.compute_fov((0, 2), radius=20)
check(upper.is_in_fov(5, 2), "upper storey: sees across the whole floor")
check(ground.find_path((0, 2), (5, 2)) is None, "ground storey: the wall splits the floor")
check(upper.find_path((0, 2), (5, 2)) is not None, "upper storey: a path across")

if failures:
    for f in failures:
        print("FAIL:", f)
    sys.exit(1)
print("PASS")
sys.exit(0)
