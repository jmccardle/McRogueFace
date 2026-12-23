"""docs/grid-cell-sizes.md (#455): every code fence runs, and does what the guide says it does.

Each ```python fence must sit directly under a `<!-- recipe: NAME -->` marker, and every marker
has a driver here (an unmarked fence, a non-python fence, or a marker with no driver, fails).
  * minimap: the view is 320x200 in 4x4 cells drawn from high_contrast while the main view keeps
    16x16; center_camera() and a click on the minimap work in its 4-pixel cells; the
    TextureWarning the override gives is silenced by the recipe's filter.
  * clean_chain: the game resolution is half the window's (fit), the grid draws 16-px sprites at
    zoom 2, so a cell is 32 game pixels: a click in game coordinates (automation.click takes game
    coordinates, #601, so the window-to-game mapping is not exercised here) 32 px per cell in finds
    the right cell, and the
    screenshot (the window's frame) shows every sprite pixel as an exact 4x4 block.
"""
import os
import re
import sys
import tempfile
import warnings
from pathlib import Path

import mcrfpy
from mcrfpy import automation

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "regression"))
from _png import read_png  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent.parent
GUIDE = ROOT / "docs" / "grid-cell-sizes.md"
MARKER_RE = re.compile(r"^<!-- recipe: (\w+) -->$")
DRIVERS = ("minimap", "clean_chain")

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def fences(path):
    lines = path.read_text(encoding="utf-8").splitlines()
    found = {}
    for i, line in enumerate(lines):
        if line == "```python":
            m = MARKER_RE.match(lines[i - 1]) if i else None
            if not m:
                failures.append(f"{path.name} line {i + 1}: a python fence with no recipe marker")
                continue
            end = next((j for j in range(i + 1, len(lines)) if lines[j] == "```"), None)
            if end is None:
                failures.append(f"{path.name} line {i + 1}: fence never closed")
                continue
            found[m.group(1)] = "\n".join(lines[i + 1:end]) + "\n"
        elif line.startswith("```") and line not in ("```", "```python"):
            failures.append(f"{path.name} line {i + 1}: only python fences are allowed ({line!r})")
    return found


def run(name):
    ns = {"__name__": "__recipe__", "mcrfpy": mcrfpy}
    exec(compile(recipes[name], "<" + name + ">", "exec"), ns)
    return ns


recipes = fences(GUIDE)
check(sorted(recipes) == sorted(DRIVERS), "every recipe has a driver and every driver a recipe (%r)" % sorted(recipes))

TMP = tempfile.mkdtemp(prefix="mcrf455g_")


# -- minimap ------------------------------------------------------------------------------------
def drive_minimap():
    with warnings.catch_warnings(record=True) as caught:
        warnings.simplefilter("always")
        ns = run("minimap")
        main, mini, data = ns["main"], ns["mini"], ns["data"]
        scene = mcrfpy.Scene("guide455_minimap")
        scene.children.append(main)
        scene.children.append(mini)
        mcrfpy.current_scene = scene
        automation.screenshot(os.path.join(TMP, "minimap.png"))   # draws: the warning, if any, is now
    check(not [w for w in caught if issubclass(w.category, mcrfpy.TextureWarning)],
          "minimap: the recipe's filter silences the TextureWarning (%r)" % [str(w.message) for w in caught])
    check(tuple(mini.size) == (320, 200), "minimap: the view is 320x200 (%s)" % (tuple(mini.size),))
    check(tuple(mini.render_cell_size) == (4, 4), "minimap: 4x4 render cells (%s)" % (tuple(mini.render_cell_size),))
    check(tuple(main.render_cell_size) == (16, 16), "minimap: the main view keeps 16x16 (%s)" % (tuple(main.render_cell_size),))
    check(tuple(data.cell_size) == (16, 16), "minimap: the data's cell size is untouched (%s)" % (tuple(data.cell_size),))
    hc = ns["high_contrast"]
    check((hc.sprite_width, hc.sprite_height) == (16, 16), "minimap: high_contrast has the biome's 16x16 sprites")
    mini.center_camera((40, 25))
    check(tuple(mini.center) == (160, 100), "minimap: center_camera((40, 25)) is (160, 100) px (%s)" % (tuple(mini.center),))
    clicked = []
    mini.on_cell_click = lambda pos, button, action: clicked.append((int(pos.x), int(pos.y)))
    automation.click((660 + 4 * 7 + 1, 4 * 3 + 1))
    check(clicked[:1] == [(7, 3)], "minimap: a click 4 px per cell in finds cell (7, 3) (%s)" % clicked[:1])


# -- clean_chain --------------------------------------------------------------------------------
def drive_clean_chain():
    w = mcrfpy.window
    res0, mode0 = tuple(w.game_resolution), w.scaling_mode
    ns = run("clean_chain")
    grid = ns["grid"]
    check(tuple(w.game_resolution) == (512, 384), "clean_chain: the game resolution is half the window's (%s)"
          % (tuple(w.game_resolution),))
    check(tuple(grid.render_cell_size) == (16, 16) and grid.zoom == 2, "clean_chain: 16-px cells at zoom 2")
    tiles = grid.layer("tilesprite")
    for y in range(12):
        for x in range(16):
            tiles.set((x, y), (x * 7 + y * 3) % 48)   # real sprites, so the pixel check has edges
    scene = mcrfpy.Scene("guide455_chain")
    scene.children.append(grid)
    mcrfpy.current_scene = scene
    clicked = []
    grid.on_cell_click = lambda pos, button, action: clicked.append((int(pos.x), int(pos.y)))
    automation.click((32 * 3 + 1, 32 * 2 + 31))
    check(clicked[:1] == [(3, 2)], "clean_chain: a click in game coordinates, 32 px per cell in, finds cell (3, 2) (%s)" % clicked[:1])
    # the screenshot is the window's frame (1024x768): every sprite pixel is a 4x4 block
    # (zoom 2 x window scale 2); the top-left 4x4 cells are read
    path = os.path.join(TMP, "chain.png")
    automation.screenshot(path)
    sw, sh, ch, px = read_png(path, 256, 256)
    check((sw, sh) == (256, 256), "clean_chain: the screenshot has the 256x256 corner (%dx%d)" % (sw, sh))


    def at(x, y):
        i = (y * sw + x) * ch
        return bytes(px[i:i + 3])


    distinct = set(at(x, y) for y in range(256) for x in range(256))
    check(len(distinct) > 4, "clean_chain: the sampled corner shows real sprites (%d colours)" % len(distinct))
    blocks = all(at(x, y) == at(x - x % 4, y - y % 4) for y in range(256) for x in range(256))
    check(blocks, "clean_chain: every sprite pixel is an exact 4x4 block of window pixels")
    w.game_resolution, w.scaling_mode = res0, mode0


for name, drive in (("minimap", drive_minimap), ("clean_chain", drive_clean_chain)):
    if name not in recipes:
        check(False, "recipe %s missing from %s" % (name, GUIDE.name))
        continue
    drive()

if failures:
    print("FAIL: %d" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
