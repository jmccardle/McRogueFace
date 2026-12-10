"""#670 part 1: a column with no headroom is not walkable, at any reference.

A floor needs `headroom` air voxels above it, inside the grid (the grid's top counts as no
air). A crawlspace lower than that, a column solid to the top, and a slab on the grid's top
layer are not floors; the projection must not fall back to the ceiling over a crawlspace
either. A column with no floor reports the top of the highest solid at or below the
reference as its height.
"""
import sys

import mcrfpy

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)


vg = mcrfpy.VoxelGrid((6, 6, 6), cell_size=1.0)
stone = vg.add_material("stone", (128, 128, 128))
vg.fill_box((0, 0, 0), (5, 0, 5), stone)          # ground, top at 1
vg.fill_box((0, 2, 0), (1, 5, 5), stone)          # x=0..1: a crawlspace, 1 air voxel (y=1), solid to the top
vg.fill_box((2, 3, 0), (3, 3, 5), stone)          # x=2..3: a ceiling at y=3 (2 air below, 2 above)
vg.fill_box((4, 5, 0), (4, 5, 5), stone)          # x=4: a slab on the grid's top layer (4 air below)

pc = vg.project_column
for ref in (None, 1.0, 3.0, 100.0):
    kw = {} if ref is None else {"reference": ref}
    c = pc(0, 2, **kw)
    check(not c["walkable"], f"crawlspace (1 air, headroom 2), reference={ref}: not walkable: {c}")
    check(pc(0, 2, headroom=1, **kw)["walkable"] == (ref is None or ref >= 1.0),
          f"crawlspace with headroom=1, reference={ref}: walkable on the ground")
check(pc(0, 2)["height"] == 6.0, "no floor, no limit: the top of the highest solid (the grid top)")
check(pc(0, 2, reference=1.0)["height"] == 1.0, "no floor at or below 1.0: the top of the ground")

# a ceiling with 2 air above it in a 6-high grid: both floor and ceiling are standing surfaces
check(pc(2, 2)["walkable"] and pc(2, 2)["height"] == 4.0, f"default: the ceiling's top: {pc(2, 2)}")
check(pc(2, 2, reference=1.0)["walkable"] and pc(2, 2, reference=1.0)["height"] == 1.0,
      "reference=1.0: the ground under the ceiling")
check(not pc(2, 2, headroom=3)["walkable"], "headroom=3: neither has 3 air above")

# a slab on the grid top has no air above (the top counts as none): the ground is the floor
c = pc(4, 2)
check(c["walkable"] and c["height"] == 1.0, f"slab on the top layer is not a floor: {c}")
check(pc(4, 2, headroom=0)["height"] == 6.0, "headroom=0: the slab itself is a floor")
check(pc(4, 2, headroom=5)["walkable"] is False, "headroom=5: the ground has only 4 air")

# the Viewport3D projection agrees
vp = mcrfpy.Viewport3D(pos=(0, 0), size=(64, 64))
vp.grid_size = (6, 6)
vp.project_voxel_to_nav(vg)
check(not vp.at(0, 2).walkable and not vp.at(1, 2).walkable, "crawlspace cells not walkable")
check(vp.at(4, 2).walkable and vp.at(4, 2).height == 1.0, "under the top slab: the ground")
vp.project_voxel_to_nav(vg, headroom=3)
check(not vp.at(2, 2).walkable, "headroom=3: no floor under/over the ceiling")

if failures:
    for f in failures:
        print("FAIL:", f)
    sys.exit(1)
print("PASS")
sys.exit(0)
