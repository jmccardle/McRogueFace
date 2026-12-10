"""Regression test for #602 - Grid.cell_size worked but was missing from dir(Grid) and the API manifest.

grid.cell_size reached grid.grid_data.cell_size only through attribute delegation (getattro), so
the view type did not list it: dir(), the generated reference, the stubs and the manifest did not
know it existed. It is now a real property of GridView that reads and writes the GridData's
cell_size (#454, R3: the view's own draw size is view_cell_size).
"""
import sys
import types

import mcrfpy

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


check("cell_size" in dir(mcrfpy.GridView), "cell_size is in dir(GridView)")
check(isinstance(mcrfpy.GridView.__dict__.get("cell_size"), types.GetSetDescriptorType),
      "cell_size is a GridView property (getset descriptor), not delegation")
doc = mcrfpy.GridView.__dict__["cell_size"].__doc__ if "cell_size" in mcrfpy.GridView.__dict__ else ""
check("GridData" in (doc or ""), "its docstring says it is the GridData's: %r" % (doc or "")[:80])

tex = mcrfpy.Texture.from_bytes(bytes(8 * 16 * 4), 8, 16, 8, 16, name="<602>")
g = mcrfpy.Grid(grid_size=(3, 2), texture=tex)
check(tuple(g.cell_size) == (8, 16), "reads the data's cell size: %s" % (tuple(g.cell_size),))
g.cell_size = (12, 12)
check(tuple(g.grid_data.cell_size) == (12, 12), "writes the data's cell size")
check(tuple(g.size) == (36, 24), "a view at its default size follows: %s" % (tuple(g.size),))
g.cell_size = None
check(tuple(g.cell_size) == (8, 16), "None follows the texture again")
for bad, exc in (((0, 4), ValueError), ("x", TypeError)):
    try:
        g.cell_size = bad
        check(False, "cell_size = %r raises %s" % (bad, exc.__name__))
    except exc:
        check(True, "cell_size = %r raises %s" % (bad, exc.__name__))
try:
    del g.cell_size
    check(False, "del cell_size raises TypeError")
except TypeError:
    check(True, "del cell_size raises TypeError")

v = mcrfpy.GridView(grid=g.grid_data, view_cell_size=(4, 4))
check(tuple(v.cell_size) == (8, 16) and tuple(v.render_cell_size) == (4, 4),
      "on a view with view_cell_size: cell_size is still the data's")
v.grid_data = None
check(v.cell_size is None, "a view with no GridData has no cell_size (None)")
try:
    v.cell_size = (4, 4)
    check(False, "setting cell_size on a view with no GridData raises")
except ValueError:
    check(True, "setting cell_size on a view with no GridData raises ValueError")

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
