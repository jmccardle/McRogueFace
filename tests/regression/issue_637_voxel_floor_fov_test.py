"""#637: project_voxel_to_nav made every column with an opaque floor voxel opaque, so FOV in
a voxel room reached only the origin's neighbours. A column now blocks sight only if an
opaque voxel sits at eye level: `headroom` voxels above the column's own floor when the
column is walkable (so a raised walkway or a plateau is see-through to an entity standing on
it), else above the lowest floor among the column and its 8 neighbours (a pillar or wall
with no standing room on top blocks sight from the ground beside it)."""
import mcrfpy
import sys

N = 8
vg = mcrfpy.VoxelGrid((N, 5, N), cell_size=1.0)
stone = vg.add_material("stone", (128, 128, 128))
glass = vg.add_material("glass", (200, 220, 255), transparent=True)
vg.fill_box((0, 0, 0), (N - 1, 0, N - 1), stone)  # floor at y=0
vg.fill_box((4, 1, 4), (4, 3, 4), stone)          # a pillar on it, up to y=3
vg.fill_box((6, 2, 1), (6, 3, 1), stone)          # a floating block at eye height (y=2..3), no standing room on it
vg.set(1, 2, 3, stone)                            # a floating ledge at y=2 with 2 air above: walkable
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
# the ledge's column is walkable (its floor is the ledge, #670), so eye level is above it
assert vp.at(1, 3).walkable and vp.at(1, 3).transparent, "a ledge an entity can stand on is see-through"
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

# --- a raised walkway: an entity standing on it sees along it -------------------------
W = 12
wg = mcrfpy.VoxelGrid((W, 8, 5), cell_size=1.0)
ws = wg.add_material("stone", (128, 128, 128))
wg.fill_box((0, 0, 0), (W - 1, 0, 4), ws)       # ground floor at y=0
wg.fill_box((0, 0, 2), (W - 1, 3, 2), ws)       # walkway z=2, floor at y=3 (a 3-voxel step)
wg.fill_box((6, 4, 2), (6, 7, 2), ws)           # a pillar on the walkway, to the grid top
wvp = mcrfpy.Viewport3D(pos=(0, 0), size=(64, 64))
wvp.grid_size = (W, 5)
wvp.project_voxel_to_nav(wg)
assert all(wvp.at(x, 2).walkable for x in range(W) if x != 6), "the walkway is walkable"
assert all(wvp.at(x, 2).transparent for x in range(W) if x != 6), \
    [wvp.at(x, 2).transparent for x in range(W)]
assert not wvp.at(6, 2).transparent, "a pillar on the walkway blocks sight"
assert wg.project_column(3, 2)["transparent"] is True
wvp.compute_fov((0, 2), radius=20)
along = [x for x in range(W) if wvp.is_in_fov(x, 2)]
assert along[:7] == [0, 1, 2, 3, 4, 5, 6], f"from the walkway, sees along it: {along}"
assert not wvp.is_in_fov(7, 2) and not wvp.is_in_fov(8, 2), f"nothing right behind the pillar: {along}"

# --- a plateau: its rim is see-through, a wall on it is not --------------------------
pg = mcrfpy.VoxelGrid((12, 8, 12), cell_size=1.0)
ps = pg.add_material("stone", (128, 128, 128))
pg.fill_box((0, 0, 0), (11, 0, 11), ps)
pg.fill_box((3, 0, 3), (8, 4, 8), ps)           # plateau top y=4
pvp = mcrfpy.Viewport3D(pos=(0, 0), size=(64, 64))
pvp.grid_size = (12, 12)
pvp.project_voxel_to_nav(pg)
row = [pvp.at(x, 5).transparent for x in range(12)]
assert all(row), f"plateau row z=5 (rim included) is see-through: {row}"
pvp.compute_fov((5, 5), radius=20)
assert all(pvp.is_in_fov(x, z) for x in range(3, 9) for z in range(3, 9)), "sees the whole plateau top"
pg.fill_box((7, 5, 3), (7, 7, 8), ps)           # a wall on the plateau, to the grid top
pvp.project_voxel_to_nav(pg)
assert not any(pvp.at(7, z).transparent for z in range(3, 9)), "a wall on the plateau blocks sight"
pvp.compute_fov((4, 5), radius=20)
assert pvp.is_in_fov(6, 5) and pvp.is_in_fov(7, 5), "sees up to the wall"
assert not pvp.is_in_fov(8, 5), "nothing behind the wall"
# a wall on the ground, to the grid top, beside the plateau, blocks too
pg.fill_box((1, 1, 0), (1, 7, 11), ps)
pvp.project_voxel_to_nav(pg)
assert not any(pvp.at(1, z).transparent for z in range(12)), "a ground wall blocks sight"
pvp.compute_fov((2, 5), radius=20)
assert not pvp.is_in_fov(0, 5), "nothing behind the ground wall"

print("PASS")
sys.exit(0)
