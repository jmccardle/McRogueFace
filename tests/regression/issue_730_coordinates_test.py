"""#730 (review, decision B): one coordinate chain for the click test, to_local / to_global,
global_position / global_bounds and TreeView.node_at.

drawable.to_local(pos) takes game coordinates (on_click's pos) to the drawable's local space and
to_global is its inverse; both go through every ancestor's position, rotation and origin, a
ScrollView's scroll, a Grid's camera and the scene's pos -- what is drawn and hit-tested.

BEHAVIOUR CHANGE: global_position (and global_bounds) used to add the parents' positions only, so
they were wrong inside a scrolled ScrollView, under a rotated parent, a Grid camera or a scene with
a pos. They now use the same chain.
"""
import math
import sys

import mcrfpy
from mcrfpy import automation

errors = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


def near(a, b, eps=1e-3):
    return abs(a[0] - b[0]) < eps and abs(a[1] - b[1]) < eps


def xy(v):
    return (v.x, v.y)


sc = mcrfpy.Scene("t730_coords")
mcrfpy.current_scene = sc
sc.pos = (30, 20)

# ---- a scrolled ScrollView in a scene with a pos ---------------------------------------------
sv = mcrfpy.ScrollView(pos=(50, 60), size=(200, 150))
sc.children.append(sv)
child = mcrfpy.Frame(pos=(10, 200), size=(40, 30))
sv.children.append(mcrfpy.Frame(pos=(0, 0), size=(10, 600)))   # content to scroll
sv.children.append(child)
sv.scroll = (0, 150)
want = (30 + 50 + 10, 20 + 60 + 200 - 150)
check(near(xy(child.global_position), want),
      f"global_position follows the scroll and scene.pos: {xy(child.global_position)} want {want}")
check(near(xy(child.to_global((0, 0))), want), "to_global((0, 0)) of an unrotated drawable is global_position")
gb = child.global_bounds
check(near((gb[0].x, gb[0].y), want) and near((gb[1].x, gb[1].y), (40, 30)), f"global_bounds too: {gb}")
check(near(xy(child.to_local(want)), (0, 0)), "to_local is the inverse")

# the click test agrees: a click at to_global(p) reaches the child with pos, and to_local(pos) == p
got = []
child.on_click = lambda pos, b, a: got.append((pos.x, pos.y)) or True
local_pt = (12, 7)   # automation clicks whole pixels
g = child.to_global(local_pt)
automation.click((g.x, g.y))
check(got and near(child.to_local(got[0]), local_pt) if got else False,
      f"a click at to_global(p) reaches the child; to_local(on_click pos) == p: {got}")

# ---- rotation and origin, nested -------------------------------------------------------------
# #812: the plain path and the cached one place children identically (they turn with the parent)
mode_globals = []
for cached in (True, False):
    tag = "cache_subtree" if cached else "plain"
    outer = mcrfpy.Frame(pos=(300, 100), size=(200, 200), cache_subtree=cached)
    outer.origin, outer.rotation = (100, 100), 30
    inner = mcrfpy.Frame(pos=(40, 50), size=(60, 40))
    inner.origin, inner.rotation = (10, 5), -15
    outer.children.append(inner)
    sc.children.append(outer)
    mode_globals.append(xy(inner.to_global((30, 20))))
    for p in ((0, 0), (59, 39), (13.5, 21.25)):
        rt = inner.to_local(inner.to_global(p))
        check(near(xy(rt), p), f"{tag}: to_local(to_global(p)) == p under rotations: {p} -> {xy(rt)}")
    hits = []
    inner.on_click = lambda pos, b, a: hits.append((pos.x, pos.y)) or True
    g = inner.to_global((30, 20))
    automation.click((g.x, g.y))
    check(hits and near(inner.to_local(hits[0]), (30, 20), 1.0),
          f"{tag}: a click at a rotated child's to_global(p) reaches it and maps back to p: {hits}")
    a = inner.global_position
    check(near(xy(a), xy(outer.to_global(inner.pos))), f"{tag}: global_position == parent.to_global(pos) under a rotated parent")
    sc.children.remove(outer)
check(near(mode_globals[0], mode_globals[1]), f"plain and cache_subtree place a turned child alike: {mode_globals}")

# ---- a Grid's camera ---------------------------------------------------------------------------
grid = mcrfpy.Grid(grid_size=(20, 20), pos=(560, 300), size=(160, 160), texture=mcrfpy.default_texture)
sc.children.append(grid)
grid.zoom = 2.0
grid.center = (100, 120)
over = mcrfpy.Frame(pos=(96, 112), size=(16, 16))   # in grid-world pixels
grid.children.append(over)
for p in ((0, 0), (8, 8)):
    check(near(xy(over.to_local(over.to_global(p))), p, 1e-2), f"round trip through a Grid camera: {p}")
gh = []
over.on_click = lambda pos, b, a: gh.append((pos.x, pos.y)) or True
g = over.to_global((8, 8))
automation.click((g.x, g.y))
check(gh and near(over.to_local(gh[0]), (8, 8), 1.0), f"a click at a grid child's to_global reaches it: {gh}")

# ---- TreeView.node_at takes game coordinates (the pos on_click receives) ----------------------
TN = mcrfpy.TreeNode
rows = [TN(f"n{i}") for i in range(30)]
tv = mcrfpy.TreeView(pos=(10, 220), size=(150, 120), root=TN("r", children=rows))
sv.children.append(tv)
sv.scroll = (0, 200)
ch = tv.cell_size.y
pad = mcrfpy.theme.padding
target = tv.to_global((pad + 4, pad + ch * 2.5))
check(tv.node_at(target) is rows[2], f"node_at(game pos) inside a scrolled ScrollView in a moved scene: {tv.node_at(target)}")
clicked = []
tv.on_click = lambda pos, b, a: clicked.append(tv.node_at(pos)) or None
automation.click((target.x, target.y))
check(clicked and clicked[0] is rows[2] and tv.selected is rows[2],
      f"node_at(on_click's pos) is the row the click selects: {clicked} {tv.selected}")
check(tv.node_at((pad + 4, pad + ch * 2.5)) is not rows[2], "a view-relative point is not taken as game coordinates")

# ---- unparented, sceneless: local = pos offset --------------------------------------------------
lone = mcrfpy.Frame(pos=(5, 6), size=(10, 10))
lone.rotation = 90
check(near(xy(lone.to_global((1, 0))), (5, 7)), f"rotation about the origin: {xy(lone.to_global((1, 0)))}")
check(near(xy(lone.global_position), (5, 6)), "an unparented drawable's global_position is its pos")

if errors:
    print(f"FAIL: {len(errors)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
