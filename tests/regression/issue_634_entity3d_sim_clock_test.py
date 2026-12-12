"""#634 / #635: Entity3D walks and skeletal animation run on the simulation clock.

#634: an entity's walk between cells and its skeletal animation advanced only when its
viewport was drawn, on a wall clock (with any gap over 0.1 s counted as 0.016 s), so
nothing moved under mcrfpy.step(). Now every Viewport3D's entities advance with Timers and
Animations, in step()/advance() and in windowed frames, whether the viewport is drawn or
not, and a screenshot is a pure render of the current state. Walk speed is
Entity3D.move_speed: seconds per one-cell step (the 2D Entity.move_speed contract).

#635: follow_path(path) replaces the queued steps (the step in progress finishes);
follow_path(path, append=True) queues behind them.
"""
import math
import os
import sys

import mcrfpy
from mcrfpy import automation

FAILS = []


def check(cond, msg):
    if not cond:
        FAILS.append(msg)
        print("FAIL:", msg)


def close(a, b, eps=1e-4):
    return abs(a - b) <= eps


TMP = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "build")
SHOT = os.path.join(TMP, "issue_634_shot.png")

scene = mcrfpy.Scene("issue_634")
mcrfpy.current_scene = scene


def make_vp(in_scene=True):
    vp = mcrfpy.Viewport3D(pos=(0, 0), size=(160, 120))
    vp.set_grid_size(12, 4)
    vp.cell_size = 1.0
    if in_scene:
        scene.children.append(vp)
    return vp


vp = make_vp()

# --- default speed: 0.2 s per cell (5 cells/s) -------------------------------------------
e = mcrfpy.Entity3D(pos=(0, 1))
vp.entities.append(e)
check(close(e.move_speed, 0.2), f"move_speed default is 0.2, got {e.move_speed}")

path = [(1, 1), (2, 1), (3, 1), (4, 1)]
e.follow_path(path)
check(e.pos == (1, 1) and e.is_moving, "follow_path: pos is the first step at once")
x0 = e.world_x
check(close(x0, 0.5), f"world_x starts at the old cell's middle, got {x0}")

# One 0.5 s step is 0.5 s of walk: two whole cells and half of the third (no lost time).
mcrfpy.step(0.5)
check(e.pos == (3, 1), f"after 0.5 s at 0.2 s/cell the entity walks to cell 3, got {e.pos}")
check(close(e.world_x, 3.0), f"after 0.5 s the entity is halfway from 2.5 to 3.5, got {e.world_x}")
check(e.is_moving, "still moving after 0.5 s of a 0.8 s walk")
mcrfpy.step(0.3)
check(e.pos == (4, 1) and not e.is_moving and close(e.world_x, 4.5),
      f"arrives after 0.8 s, got pos {e.pos} world_x {e.world_x} moving {e.is_moving}")

# --- move_speed round-trips and sets the arrival time ------------------------------------
e.move_speed = 0.25
check(e.move_speed == 0.25, f"move_speed round-trips, got {e.move_speed}")
e.teleport(0, 1)
e.follow_path(path)                       # 4 cells at 0.25 s = 1.0 s
for i in range(7):
    mcrfpy.step(0.125)
check(e.is_moving and e.pos == (4, 1), f"0.875 s of a 1.0 s walk: still on the last step ({e.pos})")
check(close(e.world_x, 4.0), f"0.875 s: halfway through the last cell, got {e.world_x}")
mcrfpy.step(0.125)
check(not e.is_moving and close(e.world_x, 4.5), "1.0 s: arrived at 0.25 s/cell")

# A large step catches up across the whole path at once (no 0.1 s cap).
e.teleport(0, 1)
e.follow_path([(x, 1) for x in range(1, 11)])
mcrfpy.step(10.0)
check(e.pos == (10, 1) and not e.is_moving and close(e.world_x, 10.5),
      f"one 10 s step walks the whole 10-cell path, got {e.pos} {e.world_x}")

# --- invalid values ----------------------------------------------------------------------
for bad in (0, 0.0, -0.1, float("nan"), float("inf"), -float("inf")):
    try:
        e.move_speed = bad
        check(False, f"move_speed = {bad!r} should raise ValueError")
    except ValueError:
        pass
try:
    e.move_speed = "fast"
    check(False, "move_speed = 'fast' should raise TypeError")
except TypeError:
    pass
check(e.move_speed == 0.25, "a rejected value leaves move_speed unchanged")

# --- a viewport in no scene advances too (Animations and Timers do the same) --------------
lone_vp = make_vp(in_scene=False)
lone = mcrfpy.Entity3D(pos=(0, 0))
lone_vp.entities.append(lone)
lone.follow_path([(1, 0), (2, 0)])
mcrfpy.step(0.4)
check(lone.pos == (2, 0) and not lone.is_moving, f"a viewport outside the scene advances, got {lone.pos}")

# --- screenshots render, they do not advance time -----------------------------------------
e.move_speed = 0.2
e.teleport(0, 1)
e.follow_path(path)
mcrfpy.step(0.1)
before = (e.pos, e.world_pos, e.is_moving)
automation.screenshot(SHOT)
automation.screenshot(SHOT)
after = (e.pos, e.world_pos, e.is_moving)
check(before == after, f"a screenshot does not move an entity: {before} -> {after}")
mcrfpy.step(0.1)
check(close(e.world_x, 1.5), f"after the shots the walk resumes from where it was, got {e.world_x}")

# --- skeletal animation runs under step() ------------------------------------------------
model = mcrfpy.Model3D("../assets/models/sprout.glb")   # the tracked skinned sample (#717)
man = mcrfpy.Entity3D(pos=(8, 2))
vp.entities.append(man)
man.model = model
clip = model.animation_clips[0]
man.anim_clip = clip
man.anim_speed = 0.5
check(man.anim_time == 0.0, f"anim_time starts at 0, got {man.anim_time}")
mcrfpy.step(0.1)
check(close(man.anim_time, 0.05), f"anim_time advances by dt * anim_speed under step(), got {man.anim_time}")
t = man.anim_time
automation.screenshot(SHOT)
check(man.anim_time == t, f"a screenshot does not advance anim_time: {t} -> {man.anim_time}")

# A child entity (#653) plays its clip on the same clock (children cannot walk:
# follow_path() refuses on a child).
kid = mcrfpy.Entity3D()
man.children.append(kid)
kid.model = model
kid.anim_clip = clip
kid.anim_speed = 0.25
mcrfpy.step(0.2)
check(close(kid.anim_time, 0.05), f"a child entity's anim_time advances under step(), got {kid.anim_time}")
check(close(man.anim_time, t + 0.1), f"the parent's too, got {man.anim_time}")

# on_anim_complete fires from step() (a callback inside the frame) ...
seen = []
man.anim_loop = False
man.anim_speed = 1.0
man.on_anim_complete = lambda ent, name: seen.append((ent, name))
man.anim_time = 1000.0
mcrfpy.step(0.016)
check(len(seen) == 1 and seen[0][0] is man and seen[0][1] == clip,
      f"on_anim_complete is called under step() with (entity, clip), got {seen}")
check(man.anim_paused, "a clip that does not loop pauses at its end")

# ... and an exception raised in it comes out of step() (#569).
def boom(ent, name):
    raise KeyError("from on_anim_complete")

man.on_anim_complete = boom
man.anim_paused = False
man.anim_time = 1000.0
try:
    mcrfpy.step(0.016)
    check(False, "an exception in on_anim_complete should be raised out of step()")
except KeyError as exc:
    check("from on_anim_complete" in str(exc), f"the original exception comes out, got {exc!r}")
man.on_anim_complete = None

# A callback that drops viewports (its own, and one not yet updated this frame) is safe.
doomed = {"a": make_vp(in_scene=False), "b": make_vp(in_scene=False)}
d_ent = mcrfpy.Entity3D(pos=(0, 0))
doomed["a"].entities.append(d_ent)
d_ent.model = model
d_ent.anim_clip = clip
d_ent.anim_loop = False
later = mcrfpy.Entity3D(pos=(0, 0))
doomed["b"].entities.append(later)
later.follow_path([(1, 0)])
d_ent.on_anim_complete = lambda ent, name: doomed.clear()
d_ent.anim_time = 1000.0
del later
mcrfpy.step(0.016)
check(not doomed, "the callback ran and dropped both viewports")
mcrfpy.step(0.016)
check(d_ent.anim_paused, "the entity outlives its dropped viewport")

# --- #635: follow_path replaces the queue; append=True queues -----------------------------
r = mcrfpy.Entity3D(pos=(0, 2))
vp.entities.append(r)
r.move_speed = 0.25
r.follow_path([(1, 2), (2, 2), (3, 2), (4, 2), (5, 2)])
mcrfpy.step(0.375)                                  # step 1 done, halfway through (2, 2)
check(r.pos == (2, 2), f"#635 setup: walking to (2, 2), got {r.pos}")
r.follow_path([(2, 3)])                             # retarget: one cell down from (2, 2)
check(r.pos == (2, 2) and r.is_moving, "#635: the step in progress continues (no snap)")
visited = set()
for _ in range(40):
    mcrfpy.step(0.0625)
    visited.add(r.pos)
check(r.pos == (2, 3) and not r.is_moving, f"#635: ends on the new path's destination, got {r.pos}")
check(not visited & {(3, 2), (4, 2), (5, 2)}, f"#635: the old tail is not walked, visited {sorted(visited)}")

r.teleport(0, 2)
r.follow_path([(1, 2), (2, 2)])
r.follow_path([(3, 2)], append=True)
mcrfpy.step(5.0)
check(r.pos == (3, 2), f"#635: append=True queues behind the current steps, got {r.pos}")

r.teleport(0, 2)
r.follow_path([(1, 2), (2, 2), (3, 2)])
r.follow_path([])                                   # replace with nothing: like clear_path()
mcrfpy.step(5.0)
check(r.pos == (1, 2) and not r.is_moving, f"#635: follow_path([]) leaves only the step in progress, got {r.pos}")

if FAILS:
    print(f"FAIL: {len(FAILS)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
