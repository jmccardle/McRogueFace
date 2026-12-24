"""The 3D guide's claims, checked by running its snippets and driving their callbacks.

The snippet harness runs each snippet once and screenshots it; it never calls a callback
and checks nothing the guide says about the result. This test does: it loads snippets
520-533 with runpy, delivers real input (automation key and mouse events) to the callbacks
they install, and checks the behaviour docs/3D_SYSTEM_GUIDE.md describes, with pixels where
the claim is visual:

- section 1: the rotation convention (yaw 0 faces +Z and turns toward +X, pitch nose up,
  roll right side down), on a VoxelGrid, which uses the same transform as entities and mesh
  instances;
- section 3: fog vs far_clip (snippet 521's settings);
- section 4: the ground-height query equals the navigation grid's heights (522);
- section 6: the glTF models draw, in their own vertex colours, and a clip poses the skinned
  one by its anim_time (524); "Bones": a skinned from_mesh tentacle bends by its pose and the
  bulk call equals one call per bone (532); a pose holds one component over a playing clip,
  the clip still moves the other bones, bone[2] is the bone at index 2, and the breath is one
  looping chain (533);
- section 7: the voxel room's navigation and greedy meshing (525); the vehicle turns about its
  middle and drives with the keyboard (526);
- section 8: grid walking, free positioning, click-to-walk (527); a model-less entity draws
  nothing but its children do, and move_speed 0 is instant (531's "Moving parts");
- section 10: the flat-lighting recipe draws colours as they are (529);
- section 11: render_resolution scales the image up unfiltered (530).
"""
import os
import runpy
import sys
import tempfile
from pathlib import Path

import mcrfpy
from mcrfpy import automation

HERE = Path(__file__).resolve().parent
SNIPPETS = HERE.parent / "snippets"
sys.path.insert(0, str(HERE.parent / "regression"))
from _png import read_png  # noqa: E402

TMP = tempfile.mkdtemp(prefix="mcrf_guide3d_")
_n = [0]


def check(cond, what):
    if not cond:
        print(f"FAIL: {what}")
        sys.exit(1)
    print(f"  ok: {what}")


def snippet(name):
    return runpy.run_path(str(SNIPPETS / f"{name}.py"))


class Shot:
    """A screenshot of the whole window; pixel(x, y) in window coordinates."""

    def __init__(self):
        path = os.path.join(TMP, "s%d.png" % _n[0])
        _n[0] += 1
        check(automation.screenshot(path) is True, "screenshot written")
        self.w, self.h, self.ch, self.data = read_png(path)

    def pixel(self, x, y):
        i = (y * self.w + x) * self.ch
        return tuple(self.data[i:i + 3])

    def differing(self, box, bg, tol=12):
        x0, y0, x1, y1 = box
        return [(x, y) for y in range(y0, y1) for x in range(x0, x1)
                if max(abs(a - b) for a, b in zip(self.pixel(x, y), bg)) > tol]


def centroid(pts):
    return (sum(p[0] for p in pts) / len(pts), sum(p[1] for p in pts) / len(pts))


def flat_viewport(name, cam_pos, cam_target):
    """A 160 x 120 viewport at the window origin: no lighting, dither or snapping."""
    scene = mcrfpy.Scene(name)
    vp = mcrfpy.Viewport3D(pos=(0, 0), size=(160, 120), render_resolution=(160, 120),
                           camera_pos=cam_pos, camera_target=cam_target, bg_color=(0, 0, 0))
    vp.enable_dither = False
    vp.enable_vertex_snap = False
    vp.light_color = (0, 0, 0)
    vp.ambient_color = (255, 255, 255)
    vp.fog_near, vp.fog_far = 500.0, 600.0
    scene.children.append(vp)
    mcrfpy.current_scene = scene
    return vp


VP_BOX = (0, 0, 160, 120)

# --- section 1: rotation convention ----------------------------------------------------
print("section 1: rotations")


def bar(vp, **turn):
    """A 1 x 1 x 4 voxel bar from the world origin along its own +Z."""
    g = mcrfpy.VoxelGrid((1, 1, 4), cell_size=1.0)
    g.fill(g.add_material("m", color=(255, 255, 255)))
    for k, v in turn.items():
        setattr(g, k, v)
    vp.add_voxel_layer(g)
    return g


# From high above (slightly toward -Z): screen up is +Z, screen right is -X.
vp = flat_viewport("rot_yaw0", (0.0, 20.0, -0.5), (0.0, 0.0, 0.0))
bar(vp)
pts = Shot().differing(VP_BOX, (0, 0, 0))
cx, cy = centroid(pts)
check(cy < 60 - 5 and abs(cx - 80) < 4, f"rotation 0: the bar points along +Z (up on screen), centroid {cx:.0f},{cy:.0f}")
vp = flat_viewport("rot_yaw90", (0.0, 20.0, -0.5), (0.0, 0.0, 0.0))
bar(vp, rotation=90.0)
cx, cy = centroid(Shot().differing(VP_BOX, (0, 0, 0)))
check(cx < 80 - 5 and abs(cy - 60) < 4, f"rotation 90: the bar turned toward +X (left on screen), centroid {cx:.0f},{cy:.0f}")

# From the -X side looking along +X: screen right is +Z.
vp = flat_viewport("rot_pitch", (-12.0, 0.0, 2.0), (0.0, 0.0, 2.0))
bar(vp, pitch=20.0)
pts = Shot().differing(VP_BOX, (0, 0, 0))
xs = sorted(p[0] for p in pts)
left = [p for p in pts if p[0] < xs[len(xs) // 4]]
right = [p for p in pts if p[0] > xs[3 * len(xs) // 4]]
check(centroid(right)[1] < centroid(left)[1] - 2, "pitch 20: the +Z end (screen right) is higher: nose up")

# From behind (-Z) looking along +Z: screen right is -X, the bar's right side.
# A bar along +X from the origin lies on the left; positive roll lifts it (right side down).
vp = flat_viewport("rot_roll", (0.0, 0.0, -12.0), (0.0, 0.0, 0.0))
g = mcrfpy.VoxelGrid((4, 1, 1), cell_size=1.0)
g.fill(g.add_material("m", color=(255, 255, 255)))
g.roll = 20.0
vp.add_voxel_layer(g)
pts = Shot().differing(VP_BOX, (0, 0, 0))
xs = sorted(p[0] for p in pts)
left = [p for p in pts if p[0] < xs[len(xs) // 4]]
right = [p for p in pts if p[0] > xs[3 * len(xs) // 4]]
check(centroid(left)[1] < centroid(right)[1] - 2, "roll 20: the left (+X) side rises, the right side goes down")

# --- section 3: fog vs far_clip ------------------------------------------------------------
print("section 3: fog and clipping")
s521 = snippet("521_3d_fog_and_clip")
fvp = s521["vp"]
check(fvp.fog_far <= fvp.far_clip and fvp.fog_color == fvp.bg_color,
      "521 fades to the background before the clip plane (fog_far <= far_clip, fog = bg)")
vp = flat_viewport("fog", (0.0, 0.0, 0.0), (0.0, 0.0, 1.0))
vp.fog_color = (90, 100, 120)
vp.near_clip, vp.far_clip = 0.1, 60.0
vp.fog_near, vp.fog_far = 15.0, 40.0
vp.add_mesh("m", mcrfpy.Model3D.cube(1.0, color=(255, 0, 0)), pos=(0.0, 0.0, 5.0))
check(Shot().pixel(80, 60) == (255, 0, 0), "before fog_near: the colour is untouched")
vp.clear_meshes("m")
vp.add_mesh("m", mcrfpy.Model3D.cube(4.0, color=(255, 0, 0)), pos=(0.0, 0.0, 50.0))
c = Shot().pixel(80, 60)
check(max(abs(a - b) for a, b in zip(c, (90, 100, 120))) <= 8, f"past fog_far: fog_color, got {c}")
vp.clear_meshes("m")
vp.add_mesh("m", mcrfpy.Model3D.cube(4.0, color=(255, 0, 0)), pos=(0.0, 0.0, 70.0))
check(Shot().pixel(80, 60) == (0, 0, 0), "past far_clip: not drawn (background)")

# --- section 4: terrain queries -------------------------------------------------------------
print("section 4: terrain")
s522 = snippet("522_3d_terrain")
tvp, ground_height = s522["vp"], s522["ground_height"]
check(tvp.grid_size == (33, 33), f"apply_heightmap sized the grid to the map, got {tvp.grid_size}")
for x, z in ((0, 0), (5, 9), (20, 31), (32, 32)):
    check(abs(ground_height(float(x), float(z)) - tvp.at(x, z).height) < 1e-4,
          f"ground_height({x}, {z}) equals the grid's height at that sample")

# --- section 6: glTF models and animation -----------------------------------------------------

s524 = snippet("524_3d_gltf")
gvp, crystal, sprout, still = s524["vp"], s524["crystal"], s524["sprout"], s524["still"]
check(not crystal.has_skeleton and crystal.bounds[0][1] == 0.0 and s524["height"] == 1.25,
      "524: the crystal is static, stands on y = 0 and is 1.25 tall, as the snippet says")
check(s524["sprout_model"].bone_count == 3 and s524["sprout_model"].animation_clips == ["idle", "walk"],
      "524: the sprout has 3 bones and the clips idle and walk, as the snippet prints")
VIEW = (32, 32, 672, 512)                       # the snippet's viewport, in window pixels


def tally(shot):
    """The viewport's pixels by family: the crystal's blues, the stalks' greens, the buds'
    warm colours. The ground is a grey-green and the sky a grey-blue: neither is any of them."""
    blue, green, warm = set(), set(), set()
    for y in range(VIEW[1], VIEW[3], 2):
        for x in range(VIEW[0], VIEW[2], 2):
            r, g, b = shot.pixel(x, y)
            if b > 150 and b > r + 40:
                blue.add((x, y))
            elif g > r + 45 and g > b + 45:
                green.add((x, y))
            elif r > 150 and r > b + 60:
                warm.add((x, y))
    return blue, green, warm


blue, green, warm = tally(Shot())
check(len(blue) > 150, f"524: the crystals draw in their blues ({len(blue)} sampled pixels)")
check(len(green) > 300 and len(warm) > 40,
      f"524: both sprouts draw, green stalks and warm buds ({len(green)}, {len(warm)})")
gvp.clear_meshes("props")
blue_gone, green_same, _ = tally(Shot())
check(len(blue_gone) == 0 and green_same == green,
      f"524: the blue was the crystal mesh instances (cleared: {len(blue_gone)} left), and "
      "nothing else moved")
check(still.anim_paused and abs(still.anim_time - 0.2) < 1e-6 and sprout.anim_time == 0.0,
      "524: the paused entity holds anim_time 0.2; the playing one starts at 0")
still.anim_time = 0.0                           # the bind pose: upright
_, green_up, warm_up = tally(Shot())
check(len(green_up ^ green) > 150 and len(warm_up ^ warm) > 20,
      f"524: anim_time poses the paused sprout (bent at 0.2, upright at 0: "
      f"{len(green_up ^ green)} stalk and {len(warm_up ^ warm)} bud pixels differ)")
mcrfpy.step(0.2)
check(abs(sprout.anim_time - 0.2) < 1e-4 and still.anim_time == 0.0,
      f"524: the clock advances the playing clip ({sprout.anim_time:.3f}) and not the paused one")
_, green_walk, _ = tally(Shot())
check(len(green_walk ^ green_up) > 150,
      f"524: the playing sprout has moved after 0.2 s ({len(green_walk ^ green_up)} pixels differ)")
mcrfpy.step(0.6)                                # the 0.8 s clip is back at its start
_, green_loop, _ = tally(Shot())
check(len(green_loop ^ green_up) < 12,
      f"524: one whole loop later it is upright again ({len(green_loop ^ green_up)} pixels differ)")

# --- section 6, "Bones": skinned from_mesh, poses, bone animation -----------------------------
print("section 6: bones")
import math  # noqa: E402

for a in list(mcrfpy.animations):               # the earlier snippets' animations: not ours
    a.stop()
for q in list(mcrfpy.animation_sequences):
    q.stop()


def qclose(a, b, eps=1e-4):
    return a is not None and all(abs(x - y) < eps for x, y in zip(a, b))


s532 = snippet("532_3d_tentacle")
tm, tent = s532["tentacle_model"], s532["tentacle"]
check(tm.has_skeleton and tm.bone_count == 6 and tm.bone_names == tuple("seg%d" % i for i in range(6))
      and tm.bone_parents == (-1, 0, 1, 2, 3, 4) and tm.bone_index("seg3") == 3,
      "532: the tentacle has the six chained bones the snippet prints")
check(tm.bone_rest[2] == ((0.0, 0.5, 0.0), (0.0, 0.0, 0.0, 1.0), (1.0, 1.0, 1.0)),
      "532: a bone's rest is its translation from the parent; rotation and scale default")
s532["swaying"].stop()
TBOX = (32, 32, 672, 512)
TBG = (20, 30, 50)


def tentacle_pixels(shot):
    """Pixels of the tentacle's pinks: red and blue both well above green."""
    return {(x, y) for y in range(TBOX[1], TBOX[3], 2) for x in range(TBOX[0], TBOX[2], 2)
            if (lambda p: p[0] > p[1] + 50 and p[2] > p[1] + 30)(shot.pixel(x, y))}


check(qclose(tent.get_bone_pose(3)[1], (0.0, 0.65, 0.0)),
      "532: the rest recipe moved bone 3 to its rest translation plus 0.15")
bent = tentacle_pixels(Shot())
pose3 = tent.get_bone_pose(3)[0]
check(qclose(pose3, (0.0, 0.0, math.sin(0.15 * math.sin(-2.7)), math.cos(0.15 * math.sin(-2.7)))),
      f"532: sway(0) gave bone 3 its turn about Z, as (0, 0, sin(a/2), cos(a/2)) ({pose3})")
tent.clear_bone_pose()
straight = tentacle_pixels(Shot())
check(all(tent.get_bone_pose(i) == (None, None, None) for i in range(6)),
      "532: clear_bone_pose() drops every bone's pose")
xs = lambda px: (min(p[0] for p in px), max(p[0] for p in px))  # noqa: E731
check(len(bent) > 300 and len(straight) > 300 and xs(straight)[1] - xs(straight)[0] < xs(bent)[1] - xs(bent)[0] - 20,
      f"532: posed, the tentacle bends (x span {xs(bent)}); cleared, it stands straight ({xs(straight)})")
tent.set_bone_pose(3, translation=(0.0, 0.1, 0.0))
squashed = tentacle_pixels(Shot())
top = lambda px: min(p[1] for p in px)  # noqa: E731
check(top(squashed) > top(straight) + 20,
      f"532: translation=(0, 0.1, 0) replaces the rest 0.5: the tentacle is shorter (top y {top(straight)} -> {top(squashed)})")
tent.clear_bone_pose()
s532["sway"](1.0)
one_by_one = mcrfpy.Entity3D(model=tm)
for i in range(6):
    r = s532["rotations"]
    one_by_one.set_bone_pose(i, rotation=(r[4 * i], r[4 * i + 1], r[4 * i + 2], r[4 * i + 3]))
check(all(qclose(tent.get_bone_pose(i)[0], one_by_one.get_bone_pose(i)[0]) for i in range(6)),
      "532: set_bone_poses() with buffers is set_bone_pose() for each index")
check(mcrfpy.Entity3D(model=tm).get_bone_pose(0) == (None, None, None),
      "532: a pose is the entity's own; another entity with the model has none")
s532["swaying"].start()
before = tent.get_bone_pose(0)[0]
for _ in range(10):
    mcrfpy.step(0.016)
check(not qclose(tent.get_bone_pose(0)[0], before), "532: the timer re-poses the tentacle every frame")
s532["swaying"].stop()
try:
    mcrfpy.Model3D.from_mesh(s532["vertices"], s532["faces"], bones=[("12", -1)],
                             joints=[(0,)] * len(s532["vertices"]), weights=[(1.0,)] * len(s532["vertices"]))
    check(False, "from_mesh refuses an all-digit bone name")
except ValueError as err:
    check(True, f"from_mesh refuses an all-digit bone name ({err})")

s533 = snippet("533_3d_bone_animation")
turn = s533["turn"]
check(qclose(turn("z", 90), (0.0, 0.0, math.sqrt(0.5), math.sqrt(0.5))) and turn("x", 0) == (0.0, 0.0, 0.0, 1.0),
      "533: turn() is (x, y, z, w), w last; turn by 0 is the identity")
walker, nodder, breather = s533["walker"], s533["nodder"], s533["breather"]
tip_pose = walker.get_bone_pose("tip")
check(qclose(tip_pose[0], turn("x", -70)) and tip_pose[1] is None and tip_pose[2] is None,
      "533: get_bone_pose returns the rotation set, None for translation and scale")
check(walker.get_bone_pose("mid") == (None, None, None), "533: the walker's other bones have no pose")
nod = [a for a in mcrfpy.animations if a.property == "bone[2].rotation" and a.duration == 1.5]
check(len(nod) == 1, "533: the nodder's animate('bone[2].rotation') runs, spelt with the index")
seqs = list(mcrfpy.animation_sequences)
check(len(seqs) == 1 and seqs[0].loop and abs(seqs[0].duration - 2.4) < 1e-6,
      "533: the breath is one looping chain of two 1.2 s groups, held by the engine")

VB = (32, 32, 672, 512)


def greens(shot, x0, x1):
    return {(x, y) for y in range(VB[1], VB[3], 2) for x in range(x0, x1, 2)
            if (lambda p: p[1] > p[0] + 45 and p[1] > p[2] + 45)(shot.pixel(x, y))}


check(qclose(breather.get_bone_pose("mid")[2], (1.4, 1.15, 1.4)) and qclose(nodder.get_bone_pose(2)[0], turn("x", -40), 1e-3),
      "533: the first frame already shows motion: the breather starts full, the nodder bent")


def lower_greens(shot, who_x0, who_x1, y0=250):
    """Stalk pixels below y0 (window): the lower stalk, away from the bud and the tip."""
    return {(x, y) for y in range(y0, VB[3], 2) for x in range(who_x0, who_x1, 2)
            if (lambda p: p[1] > p[0] + 45 and p[1] > p[2] + 45)(shot.pixel(x, y))}


# Walker (screen right): with its tip posed, the clip still moves the rest of it. Paused at two
# clip times, the lower stalk differs; were the clip frozen by the pose, it would not.
walker.anim_paused = True
walker.anim_time = 0.0
low0 = lower_greens(Shot(), 400, 672)
walker.anim_time = 0.2                          # the walk's far nod
low2 = lower_greens(Shot(), 400, 672)
check(qclose(walker.get_bone_pose("tip")[0], turn("x", -70)) and len(low0) > 100 and len(low0 ^ low2) > 60,
      f"533: with the tip posed, the clip still moves the lower stalk ({len(low0 ^ low2)} of {len(low0)} pixels differ)")
walker.anim_paused = False
walker.anim_time = 0.0
for _ in range(6):
    mcrfpy.step(0.1)                            # 0.6 s
check(qclose(walker.get_bone_pose("tip")[0], turn("x", -70)) and walker.anim_time > 0.5,
      "533: while the clip plays, the tip's pose holds")
mcrfpy.step(0.6)                                # 1.2 s: the breath's first half is over
check(qclose(breather.get_bone_pose("mid")[2], (1.0, 1.0, 1.0), 1e-3)
      and qclose(breather.get_bone_pose("tip")[0], turn("x", 0), 1e-3),
      f"533: at 1.2 s the breather has breathed out ({breather.get_bone_pose('mid')[2]})")
mcrfpy.step(0.3)                                # 1.5 s
check(qclose(nodder.get_bone_pose("tip")[0], turn("x", 40), 1e-3),
      "533: bone[2] and bone[tip] are one bone: the nod ended on the tip")
walker.anim_paused = True
posed = greens(Shot(), 400, 672)
walker.clear_bone_pose("tip")
unposed = greens(Shot(), 400, 672)
check(len(posed ^ unposed) > 40 and walker.get_bone_pose("tip") == (None, None, None),
      f"533: clearing the tip's pose lets the clip's tip show ({len(posed ^ unposed)} pixels differ)")
mcrfpy.step(0.9)                                # 2.4 s: breathed in again, and looping
check(qclose(breather.get_bone_pose("mid")[2], (1.4, 1.15, 1.4), 2e-2) and seqs[0].running,
      f"533: the breath comes back in and starts over ({breather.get_bone_pose('mid')[2]})")
seqs[0].stop()

# --- section 7: voxels ----------------------------------------------------------------------
print("section 7: voxels")
s525 = snippet("525_3d_voxels")
vvp, room = s525["vp"], s525["room"]
check(vvp.at(3, 3).walkable and vvp.at(3, 3).height == 1.0, "room floor: walkable, height 1 (top of the floor voxels)")
check(not vvp.at(0, 5).walkable, "room wall: not walkable")
check(not vvp.at(11, 11).walkable, "the mound (no headroom above it): not walkable")
# A roofed room with open sky above: the default projects the roof; reference= picks the
# floor, for one layer or for all of them (#670, #693).
roofed = mcrfpy.VoxelGrid((4, 8, 4), cell_size=1.0)
slab = roofed.add_material("stone", (128, 128, 128))
roofed.fill_box((0, 0, 0), (3, 0, 3), slab)
roofed.fill_box((0, 4, 0), (3, 4, 3), slab)
rvp = mcrfpy.Viewport3D(pos=(0, 0), size=(64, 64))
rvp.set_grid_size(4, 4)
rvp.project_voxel_to_nav(roofed, headroom=2)
check(rvp.at(1, 1).height == 5.0, f"no reference: the roof is the floor (height {rvp.at(1, 1).height})")
rvp.project_voxel_to_nav(roofed, headroom=2, reference=1.0)
check(rvp.at(1, 1).walkable and rvp.at(1, 1).height == 1.0, "reference=1.0: the room's own floor")
rvp.add_voxel_layer(roofed)
rvp.project_all_voxels_to_nav(headroom=2, reference=rvp.at(1, 1).height)
check(rvp.at(1, 1).height == 1.0, "project_all_voxels_to_nav(reference=): the same storey")
room.rebuild_mesh()
greedy = room.vertex_count
room.greedy_meshing = False
room.rebuild_mesh()
plain = room.vertex_count
check(0 < greedy * 3 < plain, f"greedy meshing: far fewer vertices ({greedy} vs {plain})")

s526 = snippet("526_3d_vehicle")
car_vp, place, state = s526["vp"], s526["place"], s526["state"]
car_vp.remove_layer("ground")                    # the car alone, seen from above
car_vp.bg_color = (0, 0, 0)
car_vp.enable_dither = False
s526["driver"].stop()                          # place() by hand below
car_vp.camera_pos, car_vp.camera_target = (3.0, 25.0, 4.5), (3.0, 0.0, 5.0)
box = (32, 32, 672, 512)
place(3.0, 5.0, 0.0)
c0 = centroid(Shot().differing(box, (0, 0, 0)))
place(3.0, 5.0, 90.0)
c90 = centroid(Shot().differing(box, (0, 0, 0)))
place(3.0, 5.0, 217.0)
c217 = centroid(Shot().differing(box, (0, 0, 0)))
check(max(abs(c0[0] - c90[0]), abs(c0[1] - c90[1]), abs(c0[0] - c217[0]), abs(c0[1] - c217[1])) < 4,
      f"place(): the car turns about its middle (centroids {c0}, {c90}, {c217})")

s526["driver"].start()
place(0.0, 0.0, 0.0)
state.update(x=0.0, z=0.0, yaw=0.0, speed=0.0)
automation.keyDown("w")
for _ in range(30):
    mcrfpy.step(0.016)
check(state["z"] > 1.0 and abs(state["x"]) < 1e-6, f"W held: the car drives along +Z (x {state['x']:.2f}, z {state['z']:.2f})")
automation.keyDown("a")
for _ in range(20):
    mcrfpy.step(0.016)
automation.keyUp("a")
automation.keyUp("w")
check(state["yaw"] > 10.0 and state["x"] > 0.0, f"A held: steers left, toward +X (yaw {state['yaw']:.0f}, x {state['x']:.2f})")
s526["driver"].stop()

# --- section 8: entities -------------------------------------------------------------------
print("section 8: entities")
s527 = snippet("527_3d_entities")
evp, hero, drone = s527["vp"], s527["hero"], s527["drone"]
blocked = {(5, z) for z in range(2, 10)}
path = s527["path"]
check(path[-1] == (9, 6) and not blocked & set(path), "path_to goes around the wall to (9, 6)")
check(hero.pos == path[0] and hero.is_moving, "follow_path: pos is the first step at once, is_moving")
wx, wy, wz = hero.world_pos
check((wx, wz) == (2.5, 6.5) and wy == 0.5, f"world_pos is the cell's middle, height + 0.5, got {hero.world_pos}")
automation.screenshot(os.path.join(TMP, "walk.png"))
check(hero.world_pos == (wx, wy, wz), "a screenshot does not advance the walk")
check(abs(hero.move_speed - 0.2) < 1e-6, f"move_speed: 0.2 s per cell by default, got {hero.move_speed}")
dx, dz = path[0][0] - 2, path[0][1] - 6
mcrfpy.step(0.1)                           # half of the first step
check(abs(hero.world_pos[0] - (wx + 0.5 * dx)) < 1e-4 and abs(hero.world_pos[2] - (wz + 0.5 * dz)) < 1e-4,
      f"mcrfpy.step(0.1) walks half a cell, got {hero.world_pos}")
mcrfpy.step(0.2 * len(path))
check(hero.pos == (9, 6) and not hero.is_moving, f"the walk ends at (9, 6) after len(path) * move_speed s, got {hero.pos}")
check(drone.pos == (0, 0) and drone.world_x == 9.5, "free positioning: world_x set, pos (the cell) unchanged")

# click-to-walk: find a window pixel whose ray hits the ground in cell (9, 3), click it
target = (9, 3)
hit_px = None
for sy in range(0, 480, 4):
    for sx in range(0, 640, 4):
        h = evp.screen_to_world(float(sx), float(sy))
        if h and int(h[0] // 1) == target[0] and int(h[2] // 1) == target[1]:
            hit_px = (int(evp.x) + sx, int(evp.y) + sy)
            break
    if hit_px:
        break
check(hit_px is not None, "a pixel of the viewport looks at cell (9, 3)")
hero.teleport(2, 2)
automation.click(hit_px)
mcrfpy.step(0.016)
expected = [(int(v.x), int(v.y)) for v in evp.find_path((2, 2), target)]  # AStarPath (#659)
check(hero.is_moving and hero.pos == expected[0], f"click: the hero sets off along the path to {target}")
# A second click before it arrives replaces the route (#635): the hero turns toward the new
# cell from the end of the step it is on.
mid = hero.pos
target2 = (9, 2)
hit2 = None
for sy in range(0, 480, 4):
    for sx in range(0, 640, 4):
        h = evp.screen_to_world(float(sx), float(sy))
        if h and int(h[0] // 1) == target2[0] and int(h[2] // 1) == target2[1]:
            hit2 = (int(evp.x) + sx, int(evp.y) + sy)
            break
    if hit2:
        break
check(hit2 is not None, "a pixel of the viewport looks at cell (9, 2)")
automation.click(hit2)
expected2 = evp.find_path(mid, target2)
mcrfpy.step(0.2 * (len(expected2) + 2))
check(hero.pos == target2 and not hero.is_moving, f"click again: the hero goes to {target2} instead, got {hero.pos}")

# --- section 8, "Moving parts": group nodes and move_speed ----------------------------------
print("section 8: moving parts")
s531 = snippet("531_3d_moving_parts")             # its own asserts are the guide's claims
check(s531["car"].model is None and len(s531["car"].children) == 7, "531: the car is a model-less root with parts")


def parts_viewport(name):
    vp = flat_viewport(name, (4.5, 0.5, -6.0), (4.5, 0.5, 4.5))
    vp.set_grid_size(8, 8)
    return vp


def cube_entity():
    e = mcrfpy.Entity3D()
    e.model = mcrfpy.Model3D.cube(1.0)
    return e


vp = parts_viewport("parts_none")
node = mcrfpy.Entity3D(pos=(4, 4))
vp.entities.append(node)
check(not Shot().differing(VP_BOX, (0, 0, 0)), "a model-less entity draws nothing")
node.model = mcrfpy.Model3D.cube(1.0)
check(len(Shot().differing(VP_BOX, (0, 0, 0))) > 20, "with Model3D.cube() the same entity draws a cube")
node.model = None
kid = cube_entity()
node.children.append(kid)
check(len(Shot().differing(VP_BOX, (0, 0, 0))) > 20, "the model-less parent's child still draws")
# Culling: the parent is far off screen (a model-less one has a point for bounds); its child,
# placed back into view by its offset, is still drawn.
node.world_x = 500.0
kid.world_x = -495.5
node.world_y = 0.5
check(abs(kid.to_world()[0] - 4.5) < 1e-4, "the child's world position is back in view")
check(len(Shot().differing(VP_BOX, (0, 0, 0))) > 20, "a child is culled by its own bounds, not its model-less parent's")
kid.world_x = -400.0
check(not Shot().differing(VP_BOX, (0, 0, 0)), "a child that is itself out of view is not drawn")

pitched = cube_entity()
node.children.append(pitched)
pitched.animate("pitch", 30.0, 0.1)
for _ in range(10):
    mcrfpy.step(0.02)
check(abs(pitched.pitch - 30.0) < 1e-3, "animate() drives a child's local pitch")

ent3, ent2 = mcrfpy.Entity3D(), mcrfpy.Entity()
for what, e in (("Entity3D", ent3), ("Entity", ent2)):
    e.move_speed = 0
    check(e.move_speed == 0.0, f"{what}.move_speed accepts 0")
    for bad in (-0.1, float("nan"), float("inf")):
        try:
            e.move_speed = bad
        except ValueError:
            continue
        check(False, f"{what}.move_speed = {bad} raises ValueError")
    check(e.move_speed == 0.0, f"{what}: a refused move_speed leaves the old one")
    try:
        e.move_speed = -1
    except ValueError as err:
        check("move_speed must be >= 0" in str(err), f"{what}: the message names the rule: {err}")
vp = parts_viewport("parts_speed")
walker = mcrfpy.Entity3D(pos=(0, 0))
walker.model = mcrfpy.Model3D.cube(1.0)
vp.entities.append(walker)
walker.move_speed = 0
walker.follow_path([(1, 0), (2, 0), (3, 0)])
check(walker.is_moving, "move_speed 0: the walk is queued until an update")
mcrfpy.step(0.001)
check(walker.pos == (3, 0) and not walker.is_moving and abs(walker.world_x - 3.5) < 1e-4,
      f"move_speed 0: one update completes the walk, got {walker.pos}")

# --- section 10: lighting --------------------------------------------------------------------
print("section 10: lighting")
s529 = snippet("529_3d_lighting")
flat = s529["flat"]
flat.enable_dither = False
img = Shot()
x0, y0 = int(flat.x), int(flat.y)
c = img.pixel(x0 + 160, y0 + 120)
check(all(abs(v - 230) <= 8 for v in c), f"flat recipe: the box's colour as it is (230 grey), got {c}")
d = s529["sunset"].light_dir
check(abs(sum(v * v for v in d) - 1.0) < 1e-5, "light_dir is normalised when set")

# --- section 11: the PS1 look ------------------------------------------------------------------
print("section 11: render_resolution")
s530 = snippet("530_3d_ps1_look")
retro = s530["retro"]
img = Shot()
rx, ry = int(retro.x), int(retro.y)
uniform = all(img.pixel(rx + bx * 3 + i, ry + by * 3 + j) == img.pixel(rx + bx * 3, ry + by * 3)
              for bx in range(20, 140, 7) for by in range(10, 110, 7)
              for i in range(3) for j in range(3))
check(uniform, "160 x 120 shown at 480 x 360: every 3 x 3 block of screen pixels is one texel")

print("PASS")
sys.exit(0)
