"""Loading a skinned, animated glTF file and playing its clips (assets/models/sprout.glb).

The engine's tracked skinned sample (tools/build_sample_models.py, #717): three joints in a
chain and the clips "idle" and "walk". This used to load RiggedSimple.glb and CesiumMan.glb,
which were never in the repository, so it ran only on machines that had them.

  1. the skeleton and clips load: bone count, clip names, mesh sizes, bounds
  2. an Entity3D plays a clip: anim_clip, anim_speed, looping and pausing under step()
  3. the pose follows anim_time, in pixels: the bud is over the root in the bind pose
     (t = 0), off to one side a quarter of the way through "walk", back at the half, off to
     the other side at three quarters; "idle" bends less, and about the other axis
  4. the static sample (crystal.glb) has no skeleton and no clips
"""
import os
import sys
import tempfile

import mcrfpy
from mcrfpy import automation

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "regression"))
from _png import read_png  # noqa: E402

SPROUT = "../assets/models/sprout.glb"
CRYSTAL = "../assets/models/crystal.glb"
TMP = tempfile.mkdtemp(prefix="mcrf_animated_model_")
failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


print("1. the skeleton and its clips load")
model = mcrfpy.Model3D(SPROUT)
check(model.has_skeleton is True, "has_skeleton")
check(model.bone_count == 3, f"3 bones, got {model.bone_count}")
check(model.animation_clips == ["idle", "walk"], f"clips idle and walk, got {model.animation_clips}")
check(model.mesh_count == 1 and model.vertex_count == 120 and model.triangle_count == 56,
      f"1 mesh, 120 vertices, 56 triangles, got {model.mesh_count}, {model.vertex_count}, "
      f"{model.triangle_count}")
(lo, hi) = model.bounds
check(lo == (-0.25, 0.0, -0.25) and hi == (0.25, 1.75, 0.25), f"bounds, got {model.bounds}")

print("2. an Entity3D plays a clip")
scene = mcrfpy.Scene("animated_model")
mcrfpy.current_scene = scene
# Looking along +Z at the sprout from in front, flat-lit on black: +X is to the LEFT of the
# image (the camera looks down +Z with +Y up), and a nod about X moves the bud toward or away
# from the camera, so the "walk" check uses a second camera looking along -X.
vp = mcrfpy.Viewport3D(pos=(0, 0), size=(200, 200), render_resolution=(200, 200),
                       camera_pos=(0.5, 0.9, -3.0), camera_target=(0.5, 0.9, 0.5),
                       bg_color=(0, 0, 0))
vp.enable_dither = False
vp.enable_vertex_snap = False
vp.light_color = (0, 0, 0)
vp.ambient_color = (255, 255, 255)
scene.children.append(vp)
vp.set_grid_size(4, 4)
ent = mcrfpy.Entity3D(pos=(0, 0))
vp.entities.append(ent)
ent.model = model
ent.world_y = 0.0
check(ent.world_pos[0] == 0.5 and ent.world_pos[2] == 0.5, f"the entity stands at (0.5, 0.5), got {ent.world_pos}")
ent.anim_clip = "walk"
check(ent.anim_clip == "walk", "anim_clip reads back")
ent.anim_speed = 2.0
check(ent.anim_speed == 2.0, "anim_speed reads back")
ent.anim_loop = True
mcrfpy.step(0.1)
check(abs(ent.anim_time - 0.2) < 1e-4, f"step(0.1) at speed 2 advances anim_time to 0.2, got {ent.anim_time}")
mcrfpy.step(0.7)
check(abs(ent.anim_time - 0.8) < 1e-3 or ent.anim_time < 0.05,
      f"a looping 0.8 s clip wraps at its end, got {ent.anim_time}")
ent.anim_paused = True
ent.anim_time = 0.5
mcrfpy.step(0.5)
check(ent.anim_time == 0.5, f"a paused clip does not advance, got {ent.anim_time}")

print("3. the pose follows anim_time")
_n = [0]


def bud_centroid():
    """Centroid (x, y) of the bud's pixels: the warm colours, where red exceeds green (the
    stalk is green)."""
    path = os.path.join(TMP, "s%d.png" % _n[0])
    _n[0] += 1
    automation.screenshot(path)
    w, h, ch, data = read_png(path)
    pts = [(x, y) for y in range(200) for x in range(200)
           if data[(y * w + x) * ch] > data[(y * w + x) * ch + 1] + 30]
    check(len(pts) > 20, f"the bud is drawn ({len(pts)} warm pixels)")
    if not pts:
        return (0.0, 0.0)
    return (sum(p[0] for p in pts) / len(pts), sum(p[1] for p in pts) / len(pts))


def pose(clip, t):
    ent.anim_clip = clip
    ent.anim_paused = True
    ent.anim_time = t
    return bud_centroid()


# "idle" sways about Z: seen along +Z the bud moves sideways.
rest = pose("idle", 0.0)
check(abs(rest[0] - 100) < 2.0, f"bind pose: the bud is over the root, x = {rest[0]:.1f}")
one_way, back, other_way = pose("idle", 0.5), pose("idle", 1.0), pose("idle", 1.5)
check(abs(one_way[0] - rest[0]) > 5 and abs(other_way[0] - rest[0]) > 5,
      f"idle: the bud is off to a side at 0.5 s and 1.5 s ({one_way[0]:.1f}, {other_way[0]:.1f} "
      f"against {rest[0]:.1f})")
check((one_way[0] - rest[0]) * (other_way[0] - rest[0]) < 0, "idle: to opposite sides")
check(abs(back[0] - rest[0]) < 1.0, f"idle: back over the root at 1.0 s, x = {back[0]:.1f}")
quarter = pose("idle", 0.25)
check(abs(quarter[0] - rest[0]) > 1.5 and abs(quarter[0] - rest[0]) < abs(one_way[0] - rest[0]) - 1.5,
      "idle: between keys the pose is interpolated (0.25 s is part of the way)")
walk_front = pose("walk", 0.2)
check(abs(walk_front[0] - rest[0]) < 1.5,
      f"walk nods about X: seen from the front the bud stays centred, x = {walk_front[0]:.1f}")

# "walk" nods about X: look along -X (from +X), where Z is across the image.
vp.camera_pos = (4.0, 0.9, 0.5)
vp.camera_target = (0.5, 0.9, 0.5)
rest_side = pose("walk", 0.0)
fwd, mid, aft = pose("walk", 0.2), pose("walk", 0.4), pose("walk", 0.6)
check(abs(rest_side[0] - 100) < 2.0, f"walk at 0 s is the bind pose, x = {rest_side[0]:.1f}")
check(abs(fwd[0] - rest_side[0]) > 15 and abs(aft[0] - rest_side[0]) > 15
      and (fwd[0] - rest_side[0]) * (aft[0] - rest_side[0]) < 0,
      f"walk: a strong nod one way at 0.2 s, the other at 0.6 s ({fwd[0]:.1f}, {aft[0]:.1f})")
check(abs(mid[0] - rest_side[0]) < 1.0, f"walk: upright again at 0.4 s, x = {mid[0]:.1f}")
check(fwd[1] > rest_side[1] + 2, "walk: the bent stalk's bud is lower than the upright one's")
idle_side = pose("idle", 0.5)
check(abs(idle_side[0] - rest_side[0]) < 1.5, "idle does not nod: from the side the bud stays centred")
check(abs(fwd[0] - rest_side[0]) > 2 * abs(one_way[0] - rest[0]),
      "walk bends more than twice as far as idle")

print("4. the static sample has no skeleton")
crystal = mcrfpy.Model3D(CRYSTAL)
check(crystal.has_skeleton is False and crystal.bone_count == 0 and crystal.animation_clips == [],
      f"crystal: no skeleton, no bones, no clips ({crystal.bone_count}, {crystal.animation_clips})")

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
