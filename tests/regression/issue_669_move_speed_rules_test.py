"""#669: Entity.move_speed (2D) and Entity3D.move_speed share one rule.

Negative raises ValueError (same message on both), non-finite raises, 0 means instant,
positive round-trips. In 3D, a walk with move_speed 0 completes on the next update: the
entity ends on the final cell and the walk finishes as a timed walk does (is_moving false,
world position on the last cell's middle). Walks have no callback; on_anim_complete is for
skeletal clips.
"""
import math
import sys

import mcrfpy

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


scene = mcrfpy.Scene("ms669")
scene.activate()
grid = mcrfpy.Grid(grid_size=(10, 10), pos=(0, 0), size=(160, 160))
scene.children.append(grid)
vp = mcrfpy.Viewport3D(pos=(0, 0), size=(160, 120), render_resolution=(160, 120))
scene.children.append(vp)
vp.set_grid_size(10, 10)
vp.cell_size = 1.0

e2 = mcrfpy.Entity((1, 1))
grid.entities.append(e2)
e3 = mcrfpy.Entity3D(pos=(1, 1))
vp.entities.append(e3)

for label, ent in (("Entity", e2), ("Entity3D", e3)):
    msgs = []
    for bad in (-1.0, -0.001):
        try:
            ent.move_speed = bad
            check(False, f"{label}: move_speed={bad} raises ValueError")
        except ValueError as ex:
            msgs.append(str(ex))
            check("move_speed must be >= 0" in str(ex), f"{label}: message names the rule: {ex}")
    for bad in (float("nan"), float("inf"), -float("inf")):
        try:
            ent.move_speed = bad
            check(False, f"{label}: move_speed={bad} raises")
        except (ValueError, OverflowError, TypeError):
            check(True, f"{label}: move_speed={bad} rejected")
    ent.move_speed = 0
    check(ent.move_speed == 0.0, f"{label}: 0 accepted and round-trips")
    ent.move_speed = 0.5
    check(ent.move_speed == 0.5, f"{label}: positive round-trips")
    ent.move_speed = 0.0
    check(ent.move_speed == 0.0, f"{label}: float 0.0 round-trips")
    # a rejected value leaves the previous one alone
    try:
        ent.move_speed = -2
    except ValueError:
        pass
    check(ent.move_speed == 0.0, f"{label}: a rejected value does not change move_speed")

# The two classes' messages are the same text.
def msg_of(ent):
    try:
        ent.move_speed = -3.0
    except ValueError as ex:
        return str(ex)
check(msg_of(e2) == msg_of(e3), f"same message on both: {msg_of(e2)!r} vs {msg_of(e3)!r}")

# --- 3D: a zero-speed walk finishes on the next update ---
e3.move_speed = 0
e3.follow_path([(2, 1), (3, 1), (4, 1), (4, 2)])
check(e3.is_moving, "3D move_speed=0: the walk is queued until the next update")
mcrfpy.step(0.016)
check(tuple(e3.pos) == (4, 2), f"3D move_speed=0 walk ends on the last cell (pos={e3.pos})")
check(not e3.is_moving, "3D move_speed=0 walk: is_moving false after one update")
check(math.isclose(e3.world_x, 4.5, abs_tol=1e-4) and math.isclose(e3.world_z, 2.5, abs_tol=1e-4),
      f"3D world position is on the last cell (world {e3.world_x}, {e3.world_z})")

# A timed walk still takes time (guards against 0 handling leaking into positive speeds).
e3.move_speed = 0.2
e3.follow_path([(5, 2), (6, 2)])
mcrfpy.step(0.1)
check(e3.is_moving, "3D move_speed=0.2: still walking after 0.1s")
mcrfpy.step(0.5)
check(tuple(e3.pos) == (6, 2) and not e3.is_moving, "3D move_speed=0.2: arrives after enough time")

if failures:
    print("FAIL: %d" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
