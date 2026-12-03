"""#612 follow-up: a Viewport3D inside a clip_children or cache_subtree Frame keeps drawing.

A caching Frame re-renders its children only while its render_dirty is set, and nothing in
the 3D code ever set it, so the viewport froze after its first draw: camera moves, entity
moves, bg_color, voxel edits and animations all left the cached picture as it was.

A visible Viewport3D now re-arms its caching ancestors every time it draws (the 3D picture
can change every frame: entity walks and animations run every frame, #634), so a cached parent re-renders
each frame while it holds a visible viewport. That is the documented cost of putting 3D in a
cached subtree.

Each scenario: shot, change one thing, shot; the second shot must show the change. Every
scenario runs inside both kinds of parent.

Needs 3D capture in automation.screenshot() (#585 / #606).
"""
import os
import sys

import mcrfpy

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "unit"))
from _vp3d_pixels import shot, px, check  # noqa: E402

FLAT = dict(light_color=(0, 0, 0), ambient_color=(255, 255, 255))
n = [0]


def setup(kind):
    n[0] += 1
    scene = mcrfpy.Scene(f"cache{n[0]}")
    holder = mcrfpy.Frame(pos=(0, 0), size=(200, 200), **{kind: True})
    vp = mcrfpy.Viewport3D(pos=(0, 0), size=(160, 120), render_resolution=(160, 120), fov=60.0,
                           camera_pos=(0, 0, 5), camera_target=(0, 0, 0),
                           bg_color=(0, 0, 0), enable_fog=False, enable_vertex_snap=False,
                           enable_dither=False, **FLAT)
    vp.add_layer("empty")
    holder.children.append(vp)
    scene.children.append(holder)
    scene.activate()
    return vp


def white(c):
    return min(c) > 200


def black(c):
    return max(c) < 20


for kind in ("cache_subtree", "clip_children"):
    # bg_color
    vp = setup(kind)
    vp.bg_color = (200, 0, 0)
    a = px(shot(), 2, 2)
    vp.bg_color = (0, 200, 0)
    b = px(shot(), 2, 2)
    check(a == (200, 0, 0) and b == (0, 200, 0), f"{kind}: bg_color change shows: {a} -> {b}")

    # camera move: a cube at the origin, then the camera looks away from it
    vp = setup(kind)
    vp.add_mesh("c", mcrfpy.Model3D.cube(2.0), (0, 0, 0))
    a = px(shot(), 80, 60)
    vp.camera_target = (30, 0, 0)
    b = px(shot(), 80, 60)
    check(white(a) and black(b), f"{kind}: camera move shows: {a} -> {b}")

    # moving entity
    vp = setup(kind)
    e = mcrfpy.Entity3D(pos=(0, 0))
    e.model = mcrfpy.Model3D.cube(2.0)
    vp.entities.append(e)
    vp.camera_pos = (0.5, 0.5, 5)
    vp.camera_target = (0.5, 0.5, 0)
    a = px(shot(), 80, 60)
    e.pos = (30, 0)
    mcrfpy.step(0.5)        # #634: the walk runs on the simulation clock, never in a draw
    b = px(shot(), 80, 60)
    check(white(a) and black(b), f"{kind}: entity move shows: {a} -> {b}")

    # VoxelGrid offset
    vp = setup(kind)
    vg = mcrfpy.VoxelGrid(size=(2, 2, 2))
    stone = vg.add_material("stone", color=mcrfpy.Color(255, 255, 255))
    vg.fill_box((0, 0, 0), (1, 1, 1), stone)
    vg.offset = (-1, -1, -1)
    vp.add_voxel_layer(vg, z_index=0)
    a = px(shot(), 80, 60)
    vg.offset = (30, 0, 0)
    b = px(shot(), 80, 60)
    check(white(a) and black(b), f"{kind}: VoxelGrid offset change shows: {a} -> {b}")

    # animated property: fov zooms in on a cube until it covers (120, 60)
    vp = setup(kind)
    vp.add_mesh("c", mcrfpy.Model3D.cube(2.0), (0, 0, 0))
    a = px(shot(), 120, 60)
    vp.animate("fov", 20.0, 0.1)
    for _ in range(5):
        mcrfpy.step(0.05)
    b = px(shot(), 120, 60)
    check(black(a) and white(b), f"{kind}: animated fov shows: {a} -> {b}")

print("PASS")
sys.exit(0)
