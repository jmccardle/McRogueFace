# ldtk_demo.py - Visual demo of the LDtk import API (mcrfpy.LdtkProject)
#
# Uses the small project tests/fixtures/test_project.ldtk (one 5x5 level, an IntGrid
# layer "Terrain" with wall/floor/water, and its auto-rule set). Three screens:
#   1. The level as authored: the editor's pre-computed auto-layer tiles on a Grid
#   2. Auto-rules at runtime: a procedural map resolved by the project's rule set
#   3. Prebuilt vs re-resolved: the level's IntGrid fed back through the rules
#
# Usage:
#   Headless:     cd build && ./mcrogueface --headless --exec ../tests/demo/standalone/ldtk_demo.py
#   Interactive:  cd build && ./mcrogueface --exec ../tests/demo/standalone/ldtk_demo.py
# Headless, screenshots go to $MCRF_DEMO_SCREENSHOT_DIR (default: the cwd).

import os
import sys

import mcrfpy
from mcrfpy import automation

# -- Asset Paths (relative to this file, never the cwd) -------------------
REPO_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(
    os.path.dirname(os.path.abspath(__file__)))))
LDTK_PATH = os.path.join(REPO_ROOT, "tests", "fixtures", "test_project.ldtk")

# -- Load Project ---------------------------------------------------------
proj = mcrfpy.LdtkProject(LDTK_PATH)
ts = proj.tileset("Test_Tileset")
texture = ts.to_texture()
rs = proj.ruleset("Terrain")
Terrain = rs.terrain_enum()
TW, TH = ts.tile_width, ts.tile_height

print(f"  Project: v{proj.version}")
print(f"  Tileset: {ts.name} ({ts.tile_count} tiles, {TW}x{TH}px)")
print(f"  Ruleset: {rs.name} ({rs.rule_count} rules, {rs.group_count} groups)")
print(f"  Terrain values: {[t.name for t in Terrain]}")
print(f"  Levels: {proj.level_names}")

level = proj.level(proj.level_names[0])
terrain_layer = next(l for l in level["layers"] if l["name"] == "Terrain")
LW, LH = terrain_layer["width"], terrain_layer["height"]
intgrid = terrain_layer["intgrid"]
auto_tiles = terrain_layer["auto_tiles"]

GRID_BG = mcrfpy.Color(30, 30, 50)
NAV = "[1] Prebuilt  [2] Procgen  [3] Compare  [ESC] Quit"


def make_scene(name, title):
    scene = mcrfpy.Scene(name)
    scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768),
                                       fill_color=mcrfpy.Color(10, 10, 15)))
    t = mcrfpy.Caption(text=title, pos=(20, 10))
    t.fill_color = mcrfpy.Color(255, 255, 255)
    scene.children.append(t)
    nav = mcrfpy.Caption(text=NAV, pos=(20, 740))
    nav.fill_color = mcrfpy.Color(120, 120, 150)
    scene.children.append(nav)
    return scene


def label(scene, text, pos, color=(180, 220, 255)):
    cap = mcrfpy.Caption(text=text, pos=pos)
    cap.fill_color = mcrfpy.Color(*color)
    scene.children.append(cap)


def make_grid(scene, layer, gw, gh, pos, size):
    """A Grid showing one TileLayer, camera centred on the whole map."""
    grid = mcrfpy.Grid(grid_size=(gw, gh), pos=pos, size=(size, size),
                       texture=texture, layers=[layer])
    grid.fill_color = GRID_BG
    # Zoom so the map fills the view, then centre it (center is in pixels).
    grid.zoom = size / max(gw * TW, gh * TH)
    grid.center = (gw * TW // 2, gh * TH // 2)
    scene.children.append(grid)
    return grid


def make_info_panel(scene, lines, x, y, w):
    panel = mcrfpy.Frame(pos=(x, y), size=(w, len(lines) * 22 + 20),
                         fill_color=mcrfpy.Color(20, 20, 30, 220),
                         outline_color=mcrfpy.Color(80, 80, 120), outline=1.5)
    scene.children.append(panel)
    for i, text in enumerate(lines):
        cap = mcrfpy.Caption(text=text, pos=(10, 10 + i * 22))
        cap.fill_color = mcrfpy.Color(200, 200, 220)
        panel.children.append(cap)


def prebuilt_layer(name):
    """A TileLayer holding the tiles the LDtk editor already computed."""
    layer = mcrfpy.TileLayer(name=name, texture=texture, grid_size=(LW, LH))
    layer.fill(-1)
    for tile in auto_tiles:
        layer.set((tile["x"], tile["y"]), tile["tile_id"])
    return layer


def resolved_layer(name, seed=0):
    """A TileLayer produced by running the rule set on the level's IntGrid."""
    dm = mcrfpy.DiscreteMap((LW, LH))
    for y in range(LH):
        for x in range(LW):
            dm.set(x, y, intgrid[y * LW + x])
    layer = mcrfpy.TileLayer(name=name, texture=texture, grid_size=(LW, LH))
    layer.fill(-1)
    rs.apply(dm, layer, seed=seed)
    return layer


# ======================================================================
# SCREEN 1: Prebuilt level content
# ======================================================================
scene1 = make_scene("ldtk_prebuilt", "LDtk Prebuilt Level (auto-layer tiles from the editor)")
pre_layer = prebuilt_layer("prebuilt")
label(scene1, f"{level['name']} ({LW}x{LH})", (20, 38))
make_grid(scene1, pre_layer, LW, LH, (20, 60), 400)
make_info_panel(scene1, [
    "LDtk Prebuilt Content",
    "",
    f"Version: {proj.version}",
    f"Tileset: {ts.name}",
    f"  {ts.tile_count} tiles, {TW}x{TH}px",
    f"Level: {level['name']} ({LW}x{LH})",
    f"Layer: {terrain_layer['name']} ({terrain_layer['type']})",
    f"  auto_tiles: {len(auto_tiles)}",
    f"  intgrid cells: {len(intgrid)}",
], x=460, y=60, w=360)


# ======================================================================
# SCREEN 2: Procedural generation via auto-rules
# ======================================================================
scene2 = make_scene("ldtk_procgen", "LDtk Procedural Generation (auto-rules at runtime)")
PW, PH = 16, 16
proc_dm = mcrfpy.DiscreteMap((PW, PH), fill=int(Terrain.WALL))
for y in range(PH):
    for x in range(PW):
        d = abs(x - PW // 2 + 0.5) + abs(y - PH // 2 + 0.5)
        if d < 7:
            proc_dm.set(x, y, int(Terrain.FLOOR))
for px, py in [(6, 6), (9, 6), (6, 9), (9, 9)]:      # pillars
    proc_dm.set(px, py, int(Terrain.WALL))
for px, py in [(7, 7), (8, 7), (7, 8), (8, 8)]:      # a pond (no rule draws water)
    proc_dm.set(px, py, int(Terrain.WATER))

proc_layer = mcrfpy.TileLayer(name="procgen", texture=texture, grid_size=(PW, PH))
proc_layer.fill(-1)
rs.apply(proc_dm, proc_layer, seed=42)

resolved = rs.resolve(proc_dm, seed=42)
matched = sum(1 for t in resolved if t >= 0)
walls = sum(1 for y in range(PH) for x in range(PW) if proc_dm.get(x, y) == int(Terrain.WALL))
water = sum(1 for y in range(PH) for x in range(PW) if proc_dm.get(x, y) == int(Terrain.WATER))
print(f"  Procgen {PW}x{PH}: {matched} cells matched a rule, {len(resolved) - matched} did not")

label(scene2, f"Diamond room, pillars and a pond ({PW}x{PH}, seed=42)", (20, 38))
make_grid(scene2, proc_layer, PW, PH, (20, 60), 600)
make_info_panel(scene2, [
    "Procedural Map",
    "",
    f"Grid: {PW}x{PH}   Seed: 42",
    f"Rules: {rs.rule_count}  Groups: {rs.group_count}",
    "",
    "Input cells:",
    f"  WALL:  {walls}",
    f"  WATER: {water}",
    f"  FLOOR: {PW * PH - walls - water}",
    "",
    "Resolution:",
    f"  Matched:   {matched}/{PW * PH}",
    f"  Unmatched: {PW * PH - matched}",
    "(water has no rule)",
], x=650, y=60, w=300)


# ======================================================================
# SCREEN 3: Prebuilt vs re-resolved
# ======================================================================
scene3 = make_scene("ldtk_compare", "LDtk: Prebuilt vs Re-resolved (same tileset, same rules)")
cmp_left = prebuilt_layer("cmp_prebuilt")
cmp_right = resolved_layer("cmp_resolved")
label(scene3, "Prebuilt (from LDtk editor)", (20, 38))
make_grid(scene3, cmp_left, LW, LH, (20, 60), 350)
label(scene3, "Re-resolved (engine, same IntGrid)", (400, 38), (180, 255, 220))
make_grid(scene3, cmp_right, LW, LH, (400, 60), 350)

same = sum(1 for y in range(LH) for x in range(LW)
           if cmp_left.at(x, y) == cmp_right.at(x, y))
print(f"  Comparison {level['name']}: {same}/{LW * LH} cells match")
make_info_panel(scene3, [
    "Tile-by-Tile Comparison",
    f"Level: {level['name']} ({LW}x{LH})",
    "",
    f"  Matches:    {same}/{LW * LH}",
    f"  Mismatches: {LW * LH - same}/{LW * LH}",
    "",
    "The fixture's prebuilt tiles are",
    "hand-written, so they differ",
    "from what the rules produce.",
], x=20, y=430, w=360)


# ======================================================================
# Navigation & Screenshots
# ======================================================================
scenes = [scene1, scene2, scene3]
scene_names = ["prebuilt", "procgen", "compare"]


def on_key(key, action):
    if action != mcrfpy.InputState.PRESSED:
        return
    if key == mcrfpy.Key.NUM_1:
        mcrfpy.current_scene = scene1
    elif key == mcrfpy.Key.NUM_2:
        mcrfpy.current_scene = scene2
    elif key == mcrfpy.Key.NUM_3:
        mcrfpy.current_scene = scene3
    elif key == mcrfpy.Key.ESCAPE:
        sys.exit(0)


for s in scenes:
    s.on_key = on_key

is_headless = "headless" in str(mcrfpy.Window.get()).lower()

if is_headless:
    out_dir = os.environ.get("MCRF_DEMO_SCREENSHOT_DIR", ".")
    os.makedirs(out_dir, exist_ok=True)
    for sc, name in zip(scenes, scene_names):
        mcrfpy.current_scene = sc
        for _ in range(3):
            mcrfpy.step(0.016)
        fname = os.path.join(out_dir, f"ldtk_demo_{name}.png")
        automation.screenshot(fname)
        print(f"  Screenshot: {fname}")
    print("All screenshots captured. Done!")
    sys.exit(0)
else:
    mcrfpy.current_scene = scene1
    print("Press [1] [2] [3] to switch screens, [ESC] to quit")
