"""#588: a layer/grid membership change that raises changes nothing.

`layer.grid = other` removed the layer from its old grid before checking the new one, so a
size mismatch raised ValueError with the layer detached from both. The same "mutate, then
validate" order was in grid.add_layer() (a same-named layer was evicted before the size check)
and Grid(layers=[...]) (the layers before the bad one stayed attached to a grid that was never
built). Every entry point now validates first, then detaches and attaches.

Also gated here: add_layer() of a layer the grid already holds keeps one entry, and a layer
evicted by a same-named one is free to join another grid.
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


def raises(exc, fn):
    try:
        fn()
    except exc:
        return True
    return False


def count(grid, layer):
    return sum(1 for l in grid.layers if l is layer)


FONT = mcrfpy.Font(os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                "..", "..", "assets", "McRogueFaceMono-Regular.ttf"))
T16 = mcrfpy.Texture.from_font(FONT, 16)


def make_layer(kind, size, name=None):
    if kind == "ColorLayer":
        return mcrfpy.ColorLayer(name=name, z_index=1, grid_size=size)
    if kind == "TileLayer":
        return mcrfpy.TileLayer(name=name, z_index=1, grid_size=size)
    return mcrfpy.TerminalLayer(name=name, z_index=1, grid_size=size, texture=T16)


# 1. layer.grid = mismatched grid: still on g1, for every layer type
for kind in ("ColorLayer", "TileLayer", "TerminalLayer"):
    g1 = mcrfpy.Grid(grid_size=(10, 5), texture=mcrfpy.default_texture)
    g2 = mcrfpy.Grid(grid_size=(20, 5), texture=mcrfpy.default_texture)
    layer = make_layer(kind, (10, 5))
    g1.add_layer(layer)
    check(raises(ValueError, lambda: setattr(layer, "grid", g2)), f"{kind}: mismatched reassignment raises")
    check(layer.grid is g1.grid_data or layer.grid is g1, f"{kind}: layer.grid is still g1")
    check(count(g1, layer) == 1, f"{kind}: still in g1.layers once")
    check(count(g2, layer) == 0, f"{kind}: not in g2.layers")

# 2. a same-named layer on the target survives a failed reassignment
g1 = mcrfpy.Grid(grid_size=(10, 5), texture=mcrfpy.default_texture)
g2 = mcrfpy.Grid(grid_size=(20, 5), texture=mcrfpy.default_texture)
mover = mcrfpy.ColorLayer(name="fog", z_index=1, grid_size=(10, 5))
g1.add_layer(mover)
resident = mcrfpy.ColorLayer(name="fog", z_index=1, grid_size=(20, 5))
g2.add_layer(resident)
check(raises(ValueError, lambda: setattr(mover, "grid", g2)), "named mismatched reassignment raises")
check(count(g2, resident) == 1 and resident.grid is not None, "the target's same-named layer is not evicted")
check(count(g1, mover) == 1, "the mover is still on its grid")

# 3. add_layer: a size failure evicts nothing
g = mcrfpy.Grid(grid_size=(10, 5), texture=mcrfpy.default_texture)
keep = mcrfpy.ColorLayer(name="fog", z_index=1, grid_size=(10, 5))
g.add_layer(keep)
bad = mcrfpy.ColorLayer(name="fog", z_index=1, grid_size=(3, 3))
check(raises(ValueError, lambda: g.add_layer(bad)), "add_layer of a mismatched layer raises")
check(count(g, keep) == 1 and keep.grid is not None, "add_layer failure leaves the same-named layer")
check(bad.grid is None, "the rejected layer is not attached")

# 4. Grid(layers=[good, bad]): nothing is attached
good = mcrfpy.ColorLayer(z_index=1, grid_size=(4, 4))
wrong = mcrfpy.TileLayer(z_index=2, grid_size=(9, 9))
check(raises(ValueError, lambda: mcrfpy.Grid(grid_size=(4, 4), layers=[good, wrong])),
      "Grid(layers=) with a mismatched layer raises")
check(good.grid is None, "the layer before the bad one is not left attached")
g = mcrfpy.Grid(grid_size=(4, 4), texture=mcrfpy.default_texture)
check(not raises(ValueError, lambda: g.add_layer(good)), "and is free to join another grid")
good2 = mcrfpy.ColorLayer(z_index=1, grid_size=(4, 4))
check(raises(ValueError, lambda: mcrfpy.GridData(grid_size=(4, 4), layers=[good2, wrong])),
      "GridData(layers=) with a mismatched layer raises")
check(good2.grid is None, "GridData(layers=): nothing left attached")
check(raises(TypeError, lambda: mcrfpy.Grid(grid_size=(4, 4), layers=[good2, 5])),
      "Grid(layers=) with a non-layer raises")
check(good2.grid is None, "Grid(layers=) TypeError: nothing left attached")

# 5. Grid(layers=) naming one layer twice, or two layers by one name, raises
twice = mcrfpy.ColorLayer(z_index=1, grid_size=(4, 4))
check(raises(ValueError, lambda: mcrfpy.Grid(grid_size=(4, 4), layers=[twice, twice])),
      "Grid(layers=[a, a]) raises ValueError")
check(twice.grid is None, "Grid(layers=[a, a]): nothing attached")
n1 = mcrfpy.ColorLayer(name="x", z_index=1, grid_size=(4, 4))
n2 = mcrfpy.ColorLayer(name="x", z_index=2, grid_size=(4, 4))
check(raises(ValueError, lambda: mcrfpy.Grid(grid_size=(4, 4), layers=[n1, n2])),
      "Grid(layers=) with two layers named 'x' raises ValueError")
check(n1.grid is None and n2.grid is None, "two-names failure: nothing attached")

# 6. add_layer of a layer the grid already holds: still one entry
g = mcrfpy.Grid(grid_size=(4, 4), texture=mcrfpy.default_texture)
for kind in ("ColorLayer", "TileLayer"):
    l = make_layer(kind, (4, 4))
    g.add_layer(l)
    g.add_layer(l)
    check(count(g, l) == 1, f"{kind}: add_layer twice keeps one entry")

# 7. a layer evicted by a same-named one may join another grid
g = mcrfpy.Grid(grid_size=(4, 4), texture=mcrfpy.default_texture)
a = mcrfpy.ColorLayer(name="shade", z_index=1, grid_size=(4, 4))
b = mcrfpy.ColorLayer(name="shade", z_index=1, grid_size=(4, 4))
g.add_layer(a)
g.add_layer(b)
check(count(g, a) == 0 and count(g, b) == 1, "same-named add_layer replaces the old layer")
other = mcrfpy.Grid(grid_size=(4, 4), texture=mcrfpy.default_texture)
check(not raises(ValueError, lambda: other.add_layer(a)), "the evicted layer may join another grid")
check(count(other, a) == 1, "and is in its layers")

# 8. after a failed reassignment the layer still draws
scene = mcrfpy.Scene("issue588")
mcrfpy.current_scene = scene
g1 = mcrfpy.Grid(grid_size=(4, 4), pos=(0, 0), texture=mcrfpy.default_texture, layers=None)
g2 = mcrfpy.Grid(grid_size=(8, 8), texture=mcrfpy.default_texture, layers=None)
g1.fill_color = mcrfpy.Color(0, 0, 255)
red = mcrfpy.ColorLayer(z_index=1, grid_size=(4, 4))
g1.add_layer(red)
red.fill(mcrfpy.Color(255, 0, 0))
scene.children.append(g1)
check(raises(ValueError, lambda: setattr(red, "grid", g2)), "drawn layer: mismatched reassignment raises")
tmpdir = tempfile.mkdtemp(prefix="mcrf588_", dir=os.getcwd())
try:
    path = os.path.join(tmpdir, "shot.png")
    mcrfpy.step(0)
    automation.screenshot(path)
    w, h, ch, data = _png.read_png(path, 64, 64)
    i = (20 * w + 20) * ch
    check(tuple(data[i:i + 3]) == (255, 0, 0), "the layer still draws on g1 (got %r)" % (tuple(data[i:i + 3]),))
finally:
    shutil.rmtree(tmpdir, ignore_errors=True)

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
