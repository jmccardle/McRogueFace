"""#637: project_voxel_to_nav made every column with an opaque floor voxel opaque, so FOV in
a voxel room reached only the origin's neighbours. A column now blocks sight only if an
opaque voxel sits at eye level: `headroom` voxels above the lowest floor among the column
and its 8 neighbours (the top of a standing entity's headroom)."""
import mcrfpy
import sys

N = 8
vg = mcrfpy.VoxelGrid((N, 5, N), cell_size=1.0)
stone = vg.add_material("stone", (128, 128, 128))
glass = vg.add_material("glass", (200, 220, 255), transparent=True)
vg.fill_box((0, 0, 0), (N - 1, 0, N - 1), stone)  # floor at y=0
vg.fill_box((4, 1, 4), (4, 3, 4), stone)          # a pillar on it, up to y=3
vg.set(6, 2, 1, stone)                            # a floating block at eye height (y=2)
vg.set(1, 1, 6, stone)                            # a knee-high step (y=1)
vg.fill_box((2, 1, 2), (2, 3, 2), glass)          # a glass pillar

vp = mcrfpy.Viewport3D(pos=(0, 0), size=(64, 64))
vp.grid_size = (N, N)
vp.project_voxel_to_nav(vg, headroom=2)

# the floor is see-through; obstacles at eye level are not
assert vp.at(0, 0).transparent and vp.at(7, 7).transparent and vp.at(3, 5).transparent
assert not vp.at(4, 4).transparent, "pillar must block sight"
assert not vp.at(6, 1).transparent, "an opaque voxel at eye height must block sight"
assert vp.at(1, 6).transparent, "a knee-high step does not block sight"
assert vp.at(2, 2).transparent, "a glass pillar does not block sight"
# project_column (no Viewport3D) gives the same answer
assert vg.project_column(0, 0)["transparent"] is True
assert vg.project_column(4, 4)["transparent"] is False
assert vg.project_column(6, 1)["transparent"] is False

# walkability is unchanged: floor walkable, pillar top has 1 air voxel (< headroom 2)
assert vp.at(0, 0).walkable and vp.at(7, 7).walkable
assert not vp.at(4, 4).walkable
assert vp.at(1, 6).walkable  # standing on the step: 3 air voxels above

vp.compute_fov((0, 0), radius=0)
assert vp.is_in_fov(7, 0), "sees along the far wall"
assert vp.is_in_fov(0, 7)
assert vp.is_in_fov(3, 3)
assert vp.is_in_fov(4, 4), "the pillar itself is lit (light_walls)"
assert not vp.is_in_fov(6, 6) and not vp.is_in_fov(7, 7), "nothing behind the pillar"
seen = sum(vp.is_in_fov(x, z) for x in range(N) for z in range(N))
assert seen > 40, f"FOV sees only {seen} cells"

print("PASS")
sys.exit(0)
