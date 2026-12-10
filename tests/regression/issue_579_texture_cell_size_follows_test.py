"""#579: setting grid.texture sets grid.cell_size, unless cell_size was assigned.

A grid built with texture=t took t's sprite size as its cell size, but a later
`grid.texture = t2` kept t's: a new atlas (Texture.from_font, swapped into a TerminalLayer's
grid) drew scaled into the old cells. The rule now:
  - Until cell_size is assigned, it follows the texture: every texture set, at construction
    or later, makes it that texture's sprite size. Removing the texture keeps the last one.
  - Assigning cell_size (or cell_width / cell_height) fixes it: later textures keep it.
  - Assigning cell_size = None follows the texture again.
grid_size never changes; a view left at its default size follows the cells (as before), a
view given a size keeps it.
"""
import os
import shutil
import sys
import tempfile
import warnings

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _png  # noqa: E402
import mcrfpy  # noqa: E402
from mcrfpy import automation  # noqa: E402

warnings.simplefilter("ignore", mcrfpy.TextureWarning)
failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def size(tex):
    return (tex.sprite_width, tex.sprite_height)


FONT = mcrfpy.Font(os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                "..", "..", "assets", "McRogueFaceMono-Regular.ttf"))
T16 = mcrfpy.Texture.from_font(FONT, 16)
T24 = mcrfpy.Texture.from_font(FONT, 24)
DT = mcrfpy.default_texture
assert size(T16) != size(T24) and size(T24) != size(DT)

# 1. the issue's case: built with a texture, then a new atlas
g = mcrfpy.Grid(grid_size=(4, 4), texture=DT)
check(tuple(g.cell_size) == size(DT), "texture= sets cell_size")
g.texture = T24
check(tuple(g.cell_size) == size(T24), "a later texture sets cell_size to its sprite size")
check(tuple(g.size) == (4 * T24.sprite_width, 4 * T24.sprite_height),
      "a view at its default size follows the new cells")
check(tuple(g.grid_size) == (4, 4), "grid_size does not change")
g.texture = None
check(tuple(g.cell_size) == size(T24), "removing the texture keeps the size")
g.texture = T16
check(tuple(g.cell_size) == size(T16), "and the next texture is followed again")

# 2. an assigned cell_size is kept, whichever came first
g = mcrfpy.Grid(grid_size=(4, 4), texture=DT)
g.cell_size = (20, 20)
g.texture = T24
check(tuple(g.cell_size) == (20, 20), "texture= then cell_size=: later textures keep it")
g = mcrfpy.Grid(grid_size=(4, 4))
g.cell_size = (9, 9)
g.texture = T16
check(tuple(g.cell_size) == (9, 9), "cell_size= then a texture: kept")
g = mcrfpy.Grid(grid_size=(4, 4), texture=DT)
g.cell_width = 10
g.texture = T24
check(tuple(g.cell_size) == (10, DT.sprite_height), "cell_width= fixes the size too")
g.cell_size = None
check(tuple(g.cell_size) == size(T24), "cell_size = None follows the current texture")
g.texture = T16
check(tuple(g.cell_size) == size(T16), "and later ones")

# 3. GridData directly, and a view given an explicit size keeps it
d = mcrfpy.GridData(grid_size=(3, 3), texture=T16)
d.texture = T24
check(tuple(d.cell_size) == size(T24), "GridData.texture follows the same rule")
v = mcrfpy.Grid(grid=d, size=(100, 50))
d.texture = T16
check(tuple(v.cell_size) == size(T16) and tuple(v.size) == (100, 50),
      "a view given a size keeps it while the cells change")

# 4. the motivating case: a TerminalLayer's grid swapped to a new from_font atlas
scene = mcrfpy.Scene("issue579")
mcrfpy.current_scene = scene
term = mcrfpy.TerminalLayer(texture=T16, grid_size=(10, 3))
g = mcrfpy.Grid(grid_size=(10, 3), pos=(0, 0), texture=term.texture, layers=[term])
g.fill_color = mcrfpy.Color(0, 0, 0)
scene.children.append(g)
term.write(b"\x1b[47m          \x1b[0m")   # row 0: ten white-background cells
term.texture = T24
g.texture = T24
cw, ch = size(T24)
check(tuple(g.cell_size) == (cw, ch), "TerminalLayer grid: cell_size follows the new atlas")
check(tuple(g.size) == (10 * cw, 3 * ch), "TerminalLayer grid: the view covers the new cells")
tmpdir = tempfile.mkdtemp(prefix="mcrf579_", dir=os.getcwd())
try:
    path = os.path.join(tmpdir, "shot.png")
    mcrfpy.step(0)
    automation.screenshot(path)
    W, H = 10 * cw + 8, 2 * ch + 8
    w, h, chn, data = _png.read_png(path, W, H)

    def px(x, y):
        i = (y * w + x) * chn
        return tuple(data[i:i + 3])

    def bright(p):
        return min(p) > 128

    # Row 0 is drawn at the atlas's own size: lit through x = 10*cw - 1 and y = ch - 1,
    # dark just below it (with 16 px cells it would end at 10*16 and 16).
    check(bright(px(10 * cw - 2, ch // 2)), "the last cell of row 0 is lit at the new width (%r)"
          % (px(10 * cw - 2, ch // 2),))
    check(bright(px(cw // 2, ch - 2)), "row 0 is lit down to the new cell height (%r)" % (px(cw // 2, ch - 2),))
    check(not bright(px(cw // 2, ch + 2)), "row 1 starts at the new cell height (%r)" % (px(cw // 2, ch + 2),))
    check(not bright(px(10 * cw + 2, ch // 2)), "nothing past the last cell (%r)" % (px(10 * cw + 2, ch // 2),))
finally:
    shutil.rmtree(tmpdir, ignore_errors=True)

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
