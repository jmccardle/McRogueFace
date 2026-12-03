"""#659: the 2D (Grid) and 3D (Viewport3D) navigation queries are one API.

ONE test body runs against a Grid and against a Viewport3D built from the same
walkable/transparent map (3D cell (x, z) == 2D cell (x, y); uniform cost, flat
heights) and asserts the answers are identical: A* paths (same cells, same return
type), FOV sets for every FOV algorithm and light_walls value, Dijkstra distances
and paths.
"""
import mcrfpy
import sys

#  . open    # wall (blocks both)    g glass (see through, can't walk)
#  c curtain (walk through, can't see through)
MAP = [
    "..........c.",
    ".###.......#",
    "...#..#g...#",
    "...#..#....#",
    "......#..c..",
    "..####...#..",
    "........g#..",
    "....#.......",
    "...........#",
]
W, H = len(MAP[0]), len(MAP)
CELL = {".": (True, True), "#": (False, False), "g": (False, True), "c": (True, False)}


def build_2d():
    grid = mcrfpy.Grid(grid_size=(W, H))
    for y, row in enumerate(MAP):
        for x, ch in enumerate(row):
            walkable, transparent = CELL[ch]
            grid.at(x, y).walkable = walkable
            grid.at(x, y).transparent = transparent
    return grid


def build_3d():
    vp = mcrfpy.Viewport3D(pos=(0, 0), size=(64, 64))
    vp.grid_size = (W, H)
    for z, row in enumerate(MAP):
        for x, ch in enumerate(row):
            walkable, transparent = CELL[ch]
            vp.at(x, z).walkable = walkable
            vp.at(x, z).transparent = transparent
    return vp


def cells(path):
    """An AStarPath (or None) as a list of int cells."""
    if path is None:
        return None
    assert type(path).__name__ == "AStarPath", type(path)
    return [(int(v.x), int(v.y)) for v in path]


OPEN = [(x, y) for y in range(H) for x in range(W) if CELL[MAP[y][x]][0]]


def queries(m):
    """Every answer the shared API gives for map m, as plain data."""
    out = {}

    # --- A* ---------------------------------------------------------------
    pairs = [((0, 0), (10, 8)), ((0, 8), (11, 0)), ((2, 2), (8, 5)), ((5, 5), (5, 5)),
             ((0, 0), (1, 0)), ((10, 0), (0, 7)), ((0, 0), (7, 2))]  # last: unwalkable end
    for start, end in pairs:
        out["path", start, end] = cells(m.find_path(start, end))
        out["path-diag1", start, end] = cells(m.find_path(start, end, diagonal_cost=1.0))
        out["path-4way", start, end] = cells(m.find_path(start, end, diagonal_cost=0.0))
        for h in mcrfpy.Heuristic:
            out["path-h", h, start, end] = cells(m.find_path(start, end, heuristic=h))
        out["path-w", start, end] = cells(m.find_path(start, end, weight=3.0))
    # positional form, Vector form
    out["path-vec"] = cells(m.find_path(mcrfpy.Vector(1, 1), mcrfpy.Vector(9, 7), 1.0))

    # --- FOV --------------------------------------------------------------
    for algo in mcrfpy.FOV:
        for light_walls in (True, False):
            for origin, radius in (((0, 0), 0), ((5, 4), 0), ((8, 2), 4), ((2, 7), 3)):
                r = m.compute_fov(origin, radius=radius, light_walls=light_walls, algorithm=algo)
                assert r is None, f"compute_fov returned {r!r}, expected None"
                seen = frozenset((x, y) for y in range(H) for x in range(W) if m.is_in_fov(x, y))
                assert seen == frozenset(
                    (x, y) for y in range(H) for x in range(W) if m.is_in_fov((x, y)))
                out["fov", algo, light_walls, origin, radius] = seen
    m.compute_fov((4, 4))  # defaults: radius 0, light walls, BASIC
    out["fov-default"] = frozenset((x, y) for y in range(H) for x in range(W) if m.is_in_fov(x, y))

    # --- Dijkstra ---------------------------------------------------------
    for kw in ({"root": (0, 0)}, {"root": (6, 6), "diagonal_cost": 1.0},
               {"roots": [(0, 0), (10, 8)]}, {"root": (5, 5), "radius": 3},
               {"root": (5, 5), "radius": 2, "heuristic": None}):
        d = m.get_dijkstra_map(**kw)
        assert type(d).__name__ == "DijkstraMap", type(d)
        dist = {}
        for (x, y) in OPEN:
            if d.is_exact((x, y)):
                dist[x, y] = d.distance((x, y))
        out["dijkstra", repr(sorted(kw.items()))] = (
            dist,
            {c: [(int(v.x), int(v.y)) for v in d.path_from(c)] for c in OPEN if c in dist and dist[c] is not None},
            d.window, d.complete, d.radius)
        inv = d.invert()
        out["dijkstra-inv", repr(sorted(kw.items()))] = {c: inv.distance(c) for c in dist}
    return out


def errors(m):
    """The error each bad call raises (type and message), as data."""
    out = {}
    bad = [
        lambda: m.find_path((0, 0), (99, 0)),
        lambda: m.find_path((0, 0), (1, 1), weight=0),
        lambda: m.find_path((0, 0), (1, 1), diagonal_cost=float("nan")),
        lambda: m.find_path((0, 0), "nope"),
        lambda: m.get_dijkstra_map(),
        lambda: m.get_dijkstra_map(root=(0, 0), roots=[(1, 1)]),
        lambda: m.get_dijkstra_map(root=(99, 0)),
        lambda: m.get_dijkstra_map(roots=[]),
        lambda: m.get_dijkstra_map((0, 0), radius=-1),
        lambda: m.compute_fov((0, 0), algorithm=99),
        lambda: m.compute_fov("x"),
    ]
    for i, call in enumerate(bad):
        try:
            call()
        except Exception as e:
            out[i] = (type(e).__name__, str(e))
        else:
            out[i] = "no error"
    return out


g, v = build_2d(), build_3d()
a, b = queries(g), queries(v)
assert a.keys() == b.keys()
mismatch = [k for k in a if a[k] != b[k]]
for k in mismatch[:10]:
    print("MISMATCH", k, "\n  2D:", a[k], "\n  3D:", b[k])
assert not mismatch, f"{len(mismatch)} of {len(a)} answers differ"

# sanity: the map really exercises the cases
assert a["path", (0, 0), (7, 2)] is None
assert a["path", (5, 5), (5, 5)] == []
assert a["path", (0, 0), (10, 8)] and a["path", (0, 0), (10, 8)][-1] == (10, 8)
assert any(len(s) > 20 for k, s in a.items() if k[0] == "fov")

ea, eb = errors(build_2d()), errors(build_3d())
diff = {i: (ea[i], eb[i]) for i in ea if ea[i] != eb[i]}
assert not diff, f"error behaviour differs: {diff}"
assert all(e != "no error" for e in ea.values()), ea

# Entity3D.find_path mirrors Entity.find_path; path_to stays a list of tuples like 2D's
e2 = mcrfpy.Entity(grid_pos=(0, 0))
g.entities.append(e2)
e3 = mcrfpy.Entity3D(pos=(0, 0))
v.entities.append(e3)
assert cells(e2.find_path((10, 8))) == cells(e3.find_path((10, 8)))
assert cells(e2.find_path((10, 8), diagonal_cost=1.0)) == cells(e3.find_path((10, 8), diagonal_cost=1.0))
assert e2.find_path((7, 2)) is None and e3.find_path((7, 2)) is None
assert e2.path_to(10, 8) == e3.path_to(10, 8)
assert e2.path_to((10, 8)) == e3.path_to((10, 8))
assert all(type(c) is tuple for c in e3.path_to(10, 8))

# DijkstraMap queries take an entity as the position, 2D and 3D alike
e2.grid_pos = (10, 8)
e3.pos = (10, 8)
d2, d3 = g.get_dijkstra_map((0, 0)), v.get_dijkstra_map((0, 0))
for name in ("distance", "path_from", "step_from", "is_exact", "descent_step"):
    r2, r3 = getattr(d2, name)(e2), getattr(d3, name)(e3)
    if name == "path_from":
        r2, r3 = cells(r2), cells(r3)
    elif name in ("step_from", "descent_step"):
        r2, r3 = (None if r2 is None else (int(r2.x), int(r2.y))), (None if r3 is None else (int(r3.x), int(r3.y)))
    assert r2 == r3, f"DijkstraMap.{name}(entity): 2D {r2} != 3D {r3}"
assert d3.distance(e3) == d3.distance((10, 8))


def err(fn):
    try:
        fn()
    except Exception as ex:
        return f"{type(ex).__name__}: {ex}"
    return "no error"


# an Entity3D obeys find_path's rules: in this viewport, not a child
other = build_3d()
stranger = mcrfpy.Entity3D(pos=(1, 1))
other.entities.append(stranger)
loose = mcrfpy.Entity3D(pos=(1, 1))
child = mcrfpy.Entity3D()
e3.children.append(child)
for name in ("distance", "path_from", "step_from", "is_exact", "descent_step"):
    fn = getattr(d3, name)
    assert err(lambda: fn(stranger)) == "RuntimeError: pos: Entity belongs to a different grid", err(lambda: fn(stranger))
    assert err(lambda: fn(loose)) == "RuntimeError: pos: Entity is not attached to any grid", err(lambda: fn(loose))
    assert err(lambda: fn(child)) == "RuntimeError: pos: a child Entity3D has no place on the navigation grid", \
        err(lambda: fn(child))
    # 2D's message for an unattached entity is the same
    assert err(lambda: getattr(d2, name)(mcrfpy.Entity(grid_pos=(1, 1)))) == err(lambda: fn(loose))
e3.children.remove(child)

print("PASS")
sys.exit(0)
