"""#636: 3D pathfinding honours VoxelPoint.cost, set_slope_cost's cost_multiplier and a
voxel material's path_cost (0 = impassable). Costs used to be stored and never read."""
import mcrfpy
import sys


def cells(path):
    return [(int(v.x), int(v.y)) for v in path] if path is not None else None


def open_viewport(w, d):
    vp = mcrfpy.Viewport3D(pos=(0, 0), size=(64, 64))
    vp.grid_size = (w, d)
    return vp


# --- VoxelPoint.cost: the short route is over cost-10 cells, the long one is cheap ---
vp = open_viewport(10, 7)
straight = cells(vp.find_path((0, 1), (9, 1)))
assert (5, 1) in straight, straight  # default costs: the straight row
for z in range(0, 5):
    vp.at(5, z).cost = 10.0
p = cells(vp.find_path((0, 1), (9, 1)))
assert p[-1] == (9, 1), p
assert not any(x == 5 and z < 5 for x, z in p), f"crossed the cost-10 cells: {p}"
assert (5, 5) in p or (5, 6) in p, p
# Entity3D.path_to / find_path use the same costs
e = mcrfpy.Entity3D(pos=(0, 1))
vp.entities.append(e)
assert e.path_to(9, 1) == p, (e.path_to(9, 1), p)
assert cells(e.find_path((9, 1))) == p
# Dijkstra floods with the costs too: (5, 1) costs 10 to enter
d = vp.get_dijkstra_map((4, 1), diagonal_cost=1.0)
assert abs(d.distance((5, 1)) - 10.0) < 1e-3, d.distance((5, 1))
assert abs(d.distance((3, 1)) - 1.0) < 1e-3, d.distance((3, 1))
# cost 0 is impassable
for z in range(7):
    vp.at(5, z).cost = 0.0
assert vp.find_path((0, 1), (9, 1)) is None
assert e.path_to(9, 1) == []
assert vp.get_dijkstra_map((0, 1)).distance((9, 1)) is None

# --- set_slope_cost: the multiplier changes the route ---
def ridge(mult):
    vp = open_viewport(10, 7)
    for z in range(0, 3):
        vp.at(5, z).height = 0.4  # under max_slope: walkable, but sloped around it
    vp.set_slope_cost(max_slope=0.5, cost_multiplier=mult)
    return cells(vp.find_path((0, 1), (9, 1)))

flat = ridge(0.0)
steep = ridge(20.0)
assert (5, 1) in flat, flat
# sloped: the ridge and its 4-neighbours (their max neighbour height difference is 0.4)
sloped = {(x, z) for x in (4, 5, 6) for z in (0, 1, 2)} | {(5, 3)}
assert not sloped & set(steep), f"went over the costly ridge: {steep}"
assert steep[-1] == (9, 1)

# --- a material with path_cost=0 projected to nav is not crossed ---
vg = mcrfpy.VoxelGrid((10, 4, 7), cell_size=1.0)
stone = vg.add_material("stone", (128, 128, 128))
lava = vg.add_material("lava", (255, 64, 0), path_cost=0.0)
mud = vg.add_material("mud", (90, 60, 30), path_cost=8.0)
vg.fill_box((0, 0, 0), (9, 0, 6), stone)
vg.fill_box((5, 0, 0), (5, 0, 5), lava)   # a lava strip with one stone gap at z=6
vp = open_viewport(10, 7)
vp.project_voxel_to_nav(vg)
p = cells(vp.find_path((0, 1), (9, 1)))
assert p is not None and p[-1] == (9, 1), p
assert not any(x == 5 and z <= 5 for x, z in p), f"crossed lava: {p}"
assert (5, 6) in p, p
# mud: crossable, but the cheap detour wins when it is short enough
vg.fill_box((5, 0, 0), (5, 0, 5), mud)
vp.project_voxel_to_nav(vg)
p = cells(vp.find_path((0, 1), (9, 1)))
assert not any(x == 5 and z <= 5 for x, z in p), f"crossed mud: {p}"
vg.fill_box((5, 0, 6), (5, 0, 6), mud)   # no detour left: mud is the way
vp.project_voxel_to_nav(vg)
p = cells(vp.find_path((0, 1), (9, 1)))
assert p is not None and any(x == 5 for x, z in p), p

# --- cost 0 is impassable everywhere: greedy steps beyond a Dijkstra field too ---------
# (navWalkable ignored cost: step_from((11, 0)) stepped onto the cost-0 cell (10, 0) that
# find_path treats as impassable.)
for block in ("cost", "walkable"):
    vp = open_viewport(20, 1)
    if block == "cost":
        vp.at(10, 0).cost = 0.0
    else:
        vp.at(10, 0).walkable = False
    assert vp.find_path((0, 0), (15, 0)) is None, block
    d = vp.get_dijkstra_map((0, 0), radius=2)
    s = d.step_from((11, 0))
    assert s is None, f"{block}: step_from((11, 0)) stepped to {s}, onto an impassable cell"
    s = d.step_from((9, 0))
    assert s is not None and (int(s.x), int(s.y)) == (8, 0), f"{block}: step_from((9, 0)) = {s}"

print("PASS")
sys.exit(0)
