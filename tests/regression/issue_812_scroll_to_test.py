"""#812: ScrollView.scroll_to finds the drawable through every placement between it and the view.

Children turn with their parent (#812), so a drawable inside a turned Frame, or turned itself, is
not where the sum of its ancestors' positions says. scroll_to used to add those positions (and
take the drawable's unrotated box), so it scrolled to the wrong place: here, not at all for a leaf
in a turned holder, and to a partial view of a turned leaf. Now it takes the drawable's shape
through the chain (as global_bounds does) into the view's content space. A turned ScrollView scrolls
exactly as an upright one (its own placement is outside its children space).
"""
import sys

import mcrfpy

errors = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


def inside(inner, outer, tol=0.01):
    (ix, iy), (iw, ih) = inner
    (ox, oy), (ow, oh) = outer
    return ix >= ox - tol and iy >= oy - tol and ix + iw <= ox + ow + tol and iy + ih <= oy + oh + tol


scene = mcrfpy.Scene("s812_scroll_to")
mcrfpy.current_scene = scene


def view(**kw):
    sv = mcrfpy.ScrollView(pos=(200, 200), size=(100, 100), scrollbars="never", **kw)
    scene.children.append(sv)
    return sv


# 1. A leaf inside a turned holder: the holder's x axis points down, so the leaf at holder-local
#    (250, 0) is at content (40..50, 250..260). Summing positions put it at (300, 0): no scroll.
sv = view()
holder = mcrfpy.Frame(pos=(50, 0), size=(300, 20))
holder.rotation = 90
leaf = mcrfpy.Frame(pos=(250, 0), size=(10, 10))
holder.children.append(leaf)
sv.children.append(holder)
check(tuple(sv.content_size)[1] >= 300, f"the turned holder is 300 tall in content ({tuple(sv.content_size)})")
sv.scroll_to(leaf)
check(tuple(sv.scroll) == (0, 160), f"scroll_to a leaf of a turned holder scrolls down to it ({tuple(sv.scroll)})")
check(inside(leaf.global_bounds, sv.global_bounds), f"and it is in view ({leaf.global_bounds} in {sv.global_bounds})")

# 2. A turned leaf: 80x10 turned 90 at (10, 300) spans y 300..380. Its unrotated box (300..310)
#    scrolled only its top 10 px into view.
sv2 = view()
tall = mcrfpy.Frame(pos=(10, 300), size=(80, 10))
tall.rotation = 90
sv2.children.append(tall)
sv2.scroll_to(tall)
check(tuple(sv2.scroll) == (0, 280), f"scroll_to a turned leaf reveals all of it ({tuple(sv2.scroll)})")
check(inside(tall.global_bounds, sv2.global_bounds), f"and it is wholly in view ({tall.global_bounds} in {sv2.global_bounds})")
sv2.scroll_to(tall)
check(tuple(sv2.scroll) == (0, 280), "a visible turned leaf does not move the view")

# 3. The view itself turned: the same scroll as upright, and the leaf is under the view's turned box.
for rot in (0, 30):
    sv3 = view()
    sv3.origin = (50, 50)
    sv3.rotation = rot
    rows = [mcrfpy.Frame(pos=(0, 50 * i), size=(100, 50)) for i in range(10)]
    sv3.children.extend(rows)
    sv3.scroll_to(rows[7])
    check(tuple(sv3.scroll) == (0, 300), f"rotation {rot}: scroll_to the 8th row ({tuple(sv3.scroll)})")
    c = rows[7].to_global((50, 25))
    check(sv3.to_local(c).y >= 0 and sv3.to_local(c).y <= 100,
          f"rotation {rot}: the row's centre is inside the view's box ({tuple(sv3.to_local(c))})")
    scene.children.remove(sv3)

if errors:
    print(f"FAIL: {len(errors)} check(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
