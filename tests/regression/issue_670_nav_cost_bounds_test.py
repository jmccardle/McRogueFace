"""#636 follow-up / #670: 3D step costs are bounded, and sub-1 costs stay exact.

1. Every setter that feeds the nav grid (VoxelPoint.cost, set_slope_cost's cost_multiplier,
   a voxel material's path_cost) takes 0 (impassable) or a finite cost in [0.01, 1e6], else
   ValueError naming the range. NaN, negatives, 3e38 and 0.001 used to slip through (a cost
   under 0.01 truncates to a free step in libtcod's integer hundredths; a huge one overflows).
2. A radius-limited Dijkstra map over sub-1 costs equals the full field where it has a
   value: its exactness cut assumed every step costs at least 1.
3. A* finds the cheapest path over a 0.5-cost road (its distance heuristic assumed every
   step costs at least 1, so it overestimated and could settle for a dearer path).
"""
import math
import sys

import mcrfpy

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)


def vp_of(w, d):
    v = mcrfpy.Viewport3D(pos=(0, 0), size=(64, 64))
    v.grid_size = (w, d)
    return v


def raises_range(label, fn):
    try:
        fn()
    except ValueError as ex:
        check("[0.01, 1e6]" in str(ex),
              f"{label}: message does not state the range: {ex}")
        return
    except Exception as ex:
        check(False, f"{label}: expected ValueError, got {type(ex).__name__}: {ex}")
        return
    check(False, f"{label}: expected ValueError, nothing raised")


BAD = (float("nan"), float("inf"), -float("inf"), -1.0, -5.0, 0.001, 0.0099, 3e38, 1.5e6)
GOOD = (0.0, 0.01, 0.25, 1.0, 7.5, 1e6)

# --- 1. bounds, each setter independently ---------------------------------------------
v = vp_of(4, 4)
for bad in BAD:
    before = v.at(1, 1).cost
    raises_range(f"VoxelPoint.cost = {bad}", lambda: setattr(v.at(1, 1), "cost", bad))
    check(v.at(1, 1).cost == before, f"VoxelPoint.cost = {bad}: a failed set changed the cost")
for good in GOOD:
    v.at(1, 1).cost = good
    check(abs(v.at(1, 1).cost - good) <= 1e-6 * max(1.0, good), f"VoxelPoint.cost = {good} not stored")

for bad in BAD:
    raises_range(f"set_slope_cost(cost_multiplier={bad})",
                 lambda: v.set_slope_cost(max_slope=0.5, cost_multiplier=bad))
for good in GOOD:
    v.set_slope_cost(max_slope=0.5, cost_multiplier=good)
# a multiplier in range whose result leaves it raises too, and changes nothing
v = vp_of(4, 4)
v.at(1, 1).height = 2.0
raises_range("set_slope_cost result past 1e6",
             lambda: v.set_slope_cost(max_slope=10.0, cost_multiplier=1e6))
check(all(v.at(x, z).cost == 1.0 for x in range(4) for z in range(4)),
      "a failed set_slope_cost changed some costs")

vg = mcrfpy.VoxelGrid((5, 2, 1), cell_size=1.0)
for bad in BAD:
    raises_range(f"add_material(path_cost={bad})", lambda: vg.add_material("x", (1, 1, 1), path_cost=bad))
for good in GOOD:
    vg.add_material(f"ok{good}", (1, 1, 1), path_cost=good)

# --- 2. radius window exact under sub-1 costs (reviewer probe p1) ---------------------
for cost in (0.25, 0.5, 0.01):
    v2 = vp_of(20, 20)
    for x in range(20):
        for z in range(20):
            v2.at(x, z).cost = cost
    for z in range(0, 15):
        v2.at(3, z).walkable = False
    for radius in (3, 8):
        d2 = v2.get_dijkstra_map((0, 0), radius=radius, diagonal_cost=1.0)
        full = v2.get_dijkstra_map((0, 0), diagonal_cost=1.0)
        bad, over, exact = [], [], 0
        for x in range(20):
            for z in range(20):
                a, b = d2.distance((x, z)), full.distance((x, z))
                if d2.is_exact((x, z)):
                    exact += 1
                    if a != b and (a is None or b is None or abs(a - b) > 1e-3):
                        bad.append(((x, z), a, b))
                elif b is not None and a > b + 1e-3:
                    over.append(((x, z), a, b))  # an estimate is a lower bound
        check(not bad, f"cost {cost} radius {radius}: {len(bad)} exact cells differ from the full field, e.g. {bad[:3]}")
        check(not over, f"cost {cost} radius {radius}: {len(over)} estimates exceed the true distance, e.g. {over[:3]}")
        check(exact > 1, f"cost {cost} radius {radius}: only {exact} exact cells")
# an exact value must not be a window-only distance when a cheap road leaves the window
v3 = vp_of(12, 12)
road_cells = [(0, z) for z in range(1, 7)] + [(x, 6) for x in range(1, 7)] + [(6, z) for z in range(5, -1, -1)] + [(5, 0)]
for c in road_cells:
    v3.at(*c).cost = 0.01
d3 = v3.get_dijkstra_map((0, 0), radius=4, diagonal_cost=0.0)
f3 = v3.get_dijkstra_map((0, 0), diagonal_cost=0.0)
check(f3.distance((4, 0)) < 2.0, f"setup: the road is not the cheap way: {f3.distance((4, 0))}")
check(not d3.is_exact((4, 0)) or abs(d3.distance((4, 0)) - f3.distance((4, 0))) < 1e-3,
      f"radius 4: (4, 0) reported exact at {d3.distance((4, 0))}, the true distance is {f3.distance((4, 0))}")
check(d3.distance((4, 0)) <= f3.distance((4, 0)) + 1e-3, "radius 4: the estimate for (4, 0) is not a lower bound")
# 2D results unchanged: a radius-limited field equals the full one where it has a value
g = mcrfpy.Grid(grid_size=(20, 20), texture=mcrfpy.default_texture)
for x in range(20):
    for y in range(20):
        g.at(x, y).walkable = not (x == 3 and y < 15)
d2, full = g.get_dijkstra_map((0, 0), radius=8), g.get_dijkstra_map((0, 0))
check(all(d2.distance((x, y)) == full.distance((x, y)) for x in range(20) for y in range(20)
          if d2.is_exact((x, y))), "2D radius field differs from the full field")
check(d2.distance((2, 8)) == full.distance((2, 8)) and d2.distance((2, 8)) is not None,
      "2D radius field lost a cell it had")

# --- 3. A* over a 0.5-cost road agrees with Dijkstra ----------------------------------
W, D = 41, 7
road = vp_of(W, D)
for x in range(W):
    road.at(x, 0).cost = 0.5


def path_cost(vp, start, path, diag):
    total, (px, pz) = 0.0, start
    for c in path:
        x, z = int(c.x), int(c.y)
        total += vp.at(x, z).cost * (diag if (x != px and z != pz) else 1.0)
        px, pz = x, z
    return total


for diag in (0.0, 1.41):
    start, goal = (0, D - 1), (W - 1, D - 1)
    d = road.get_dijkstra_map(start, diagonal_cost=diag)
    best = d.distance(goal)
    p = road.find_path(start, goal, diagonal_cost=diag)
    check(p is not None, f"diag {diag}: no A* path")
    if p is not None:
        p = list(p)
        got = path_cost(road, start, p, diag)
        # Dijkstra truncates each step to hundredths, so allow one hundredth per step
        check(got <= best + 0.01 * len(p) + 1e-6,
              f"diag {diag}: A* path costs {got:.2f}, the cheapest costs {best:.2f}")
    e = mcrfpy.Entity3D(pos=start)
    road.entities.append(e)
    ep = e.find_path(goal, diagonal_cost=diag)
    if ep is not None:
        ep = list(ep)
        got = path_cost(road, start, ep, diag)
        check(got <= best + 0.01 * len(ep) + 1e-6,
              f"diag {diag}: Entity3D.find_path costs {got:.2f}, the cheapest {best:.2f}")
    road.entities.remove(e)
# path_to (diagonal 1.41)
e = mcrfpy.Entity3D(pos=(0, D - 1))
road.entities.append(e)
pt = e.path_to(W - 1, D - 1)
best = road.get_dijkstra_map((0, D - 1), diagonal_cost=1.41).distance((W - 1, D - 1))
got = path_cost(road, (0, D - 1), [mcrfpy.Vector(x, z) for x, z in pt], 1.41)
check(got <= best + 0.01 * len(pt) + 1e-6, f"path_to costs {got:.2f}, the cheapest {best:.2f}")

if failures:
    print("FAIL")
    for f in failures:
        print("  " + f)
    sys.exit(1)
print("PASS")
sys.exit(0)
