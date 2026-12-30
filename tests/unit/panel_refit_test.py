"""#749: Panel.keep_inside, the re-fit of a game panel to its container.

The container is the box `align` uses: the parent's own (unrotated, local) box, or the game
resolution for a panel directly in a scene. A re-fit moves the panel back inside first, then
shrinks it if it is larger than the container, never below its minimum size; when even the
minimum does not fit, the top-left corner stays visible (at the container's top-left). It runs
when the container is resized, when the game resolution changes, and when keep_inside is
turned on. The overlay (developer tools) side is panel_refit_overlay_test.py.
"""
import sys

import mcrfpy

errors = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


scene = mcrfpy.Scene("t749_refit")
mcrfpy.current_scene = scene
box = mcrfpy.Frame(pos=(10, 10), size=(400, 300))
scene.children.append(box)
sizes = []
p = mcrfpy.Panel(pos=(300, 200), size=(200, 150), title="P", parent=box,
                 on_resize=lambda s: sizes.append((s.x, s.y)))
check(p.keep_inside is False, "keep_inside defaults to False")

# Off: a container resize leaves the panel alone.
box.size = (250, 200)
check((p.x, p.y, p.w, p.h) == (300, 200, 200, 150), f"keep_inside=False: untouched ({p.x}, {p.y}, {p.w}, {p.h})")

# Turning it on re-fits at once: moved inside, no resize needed.
p.keep_inside = True
check((p.x, p.y, p.w, p.h) == (50, 50, 200, 150), f"keep_inside=True moves it inside ({p.x}, {p.y}, {p.w}, {p.h})")
check(sizes == [], f"a move alone does not fire on_resize: {sizes}")

# A panel already inside stays where it is.
box.size = (400, 300)
check((p.x, p.y) == (50, 50), "a container that grows moves nothing")

# Shrinking the container below the panel: moved first, then shrunk to fit.
box.size = (150, 100)
check((p.x, p.y, p.w, p.h) == (0, 0, 150, 100), f"shrunk to fit ({p.x}, {p.y}, {p.w}, {p.h})")
check(sizes == [(150.0, 100.0)], f"the re-fit fires on_resize once: {sizes}")
check(p.content.w == 150, "the content follows the re-fit")
sizes.clear()

# Never below the minimum: the top-left stays visible.
TH = p.title_height
box.size = (20, 20)
check((p.x, p.y) == (0, 0), f"a container smaller than the minimum keeps the top-left at its top-left ({p.x}, {p.y})")
check(p.h == 2 * TH and p.w >= 3 * TH, f"the size stops at the minimum ({p.w}, {p.h}, title {TH})")
check(len(sizes) == 1, f"on_resize fired for the shrink: {sizes}")
sizes.clear()

# The re-fit does not grow a panel back: the size it was given stays the new size.
box.size = (400, 300)
check(p.h == 2 * TH, "a container that grows again does not grow the panel")

p.size = (100, 80)
box.size = (400, 299)
# Minimized: the drawn box is the title bar.
p.pos = (0, 0)
p.minimized = True
p.pos = (10, 290)    # the title bar overflows a 299-high container, the expanded box more so
box.size = (400, 298)
check(p.y == 298 - TH and p.expanded_size == mcrfpy.Vector(100, 80),
      f"minimized: the title bar is brought inside and the expanded size kept (y {p.y}, {p.expanded_size})")
p.minimized = False

# A rotated container (#812): the re-fit is in its own local box.
box.rotation = 30
p.pos = (380, 250)
box.size = (300, 200)
check((p.x, p.y) == (200, 120), f"a rotated container: clamped in its local box ({p.x}, {p.y})")
box.rotation = 0

# Turned off again: no more re-fits.
p.keep_inside = False
p.pos = (500, 500)
box.size = (100, 100)
check((p.x, p.y, p.w) == (500, 500, 100), "keep_inside=False again: untouched")

# ---- directly in a scene: the game resolution ------------------------------------------------
win = mcrfpy.window
old_res = win.game_resolution
q = mcrfpy.Panel(pos=(700, 500), size=(300, 200), title="Q", keep_inside=True)
scene.children.append(q)
check((q.x, q.y) == (700, 500), f"inside the {old_res} game resolution: untouched ({q.x}, {q.y})")
qs = []
q.on_resize = lambda s: qs.append((s.x, s.y))
win.game_resolution = (800, 600)
check((q.x, q.y, q.w, q.h) == (500, 400, 300, 200), f"a smaller game resolution moves it inside ({q.x}, {q.y})")
win.game_resolution = (250, 600)
check((q.x, q.w) == (0, 250) and qs == [(250.0, 200.0)], f"a narrower one shrinks it ({q.x}, {q.w}, {qs})")
win.game_resolution = old_res

# A panel in another scene re-fits too (it is shown later, at the new resolution).
other = mcrfpy.Scene("t749_refit_other")
r = mcrfpy.Panel(pos=(900, 700), size=(100, 60), keep_inside=True)
other.children.append(r)
win.game_resolution = (640, 480)
check((r.x, r.y) == (540, 420), f"a panel in a scene that is not current re-fits too ({r.x}, {r.y})")
win.game_resolution = old_res

try:
    p.keep_inside = 1
    check(False, "keep_inside takes a bool only")
except TypeError:
    check(True, "keep_inside takes a bool only")

if errors:
    print(f"FAIL: {len(errors)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
