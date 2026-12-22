"""#693: project_all_voxels_to_nav takes the same `reference` as project_voxel_to_nav.

Before, it had no reference argument, so a building with a roof (or an upper storey) could
only be projected from its top surface when it was a voxel layer. The reference is world Y
(the grid's offset included) and applies to every layer; None is no limit; NaN raises.
"""
import math
import sys

import mcrfpy

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)
        print("FAIL:", msg)


W = 6
vg = mcrfpy.VoxelGrid((W, 12, W), cell_size=1.0)
stone = vg.add_material("stone", (128, 128, 128))
wood = vg.add_material("wood", (160, 110, 60), path_cost=2.0)
vg.fill_box((0, 0, 0), (W - 1, 0, W - 1), stone)      # ground floor, top at 1
vg.fill_box((0, 5, 0), (W - 1, 5, W - 1), wood)       # upper floor (a roof over the ground), top at 6
vg.offset = (0.0, 10.0, 0.0)                         # world heights: 11 and 16


def viewport():
    vp = mcrfpy.Viewport3D(pos=(0, 0), size=(64, 64))
    vp.grid_size = (W, W)
    vp.add_voxel_layer(vg)
    return vp


def heights(vp):
    return {(x, z): (vp.at(x, z).walkable, vp.at(x, z).height, vp.at(x, z).cost)
            for x in range(W) for z in range(W)}


# The default is unchanged: no limit, the top surface.
top = viewport()
top.project_all_voxels_to_nav()
check(all(math.isclose(h, 16.0) for _, h, _ in heights(top).values()),
      "default: every cell is on the upper floor (16)")

# A reference picks the storey, for every layer, exactly as project_voxel_to_nav does.
for ref, want, cost in ((11.0, 11.0, 1.0), (15.99, 11.0, 1.0), (16.0, 16.0, 2.0)):
    a = viewport()
    a.project_all_voxels_to_nav(headroom=2, reference=ref)
    b = mcrfpy.Viewport3D(pos=(0, 0), size=(64, 64))
    b.grid_size = (W, W)
    b.project_voxel_to_nav(vg, headroom=2, reference=ref)
    got = heights(a)
    check(got == heights(b), f"reference={ref}: same cells as project_voxel_to_nav")
    check(all(w and math.isclose(h, want) and math.isclose(c, cost) for w, h, c in got.values()),
          f"reference={ref}: every cell walkable at {want}, cost {cost}")

# None is the default; positional order is (headroom, reference).
n = viewport()
n.project_all_voxels_to_nav(2, None)
check(heights(n) == heights(top), "reference=None is no limit")

# Below every floor: nothing is walkable.
low = viewport()
low.project_all_voxels_to_nav(reference=10.5)
check(not any(w for w, _, _ in heights(low).values()), "a reference below every floor: no floor")

# NaN raises, and so does a non-number.
for bad, exc in ((float("nan"), ValueError), ("high", TypeError)):
    try:
        viewport().project_all_voxels_to_nav(reference=bad)
        check(False, f"reference={bad!r} should raise {exc.__name__}")
    except exc:
        pass

if failures:
    print(f"{len(failures)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
