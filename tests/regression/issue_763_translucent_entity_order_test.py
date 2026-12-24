"""#763: a translucent Entity3D (colour alpha < 255) must not hide what lies behind it.

Opaque entities draw first (static, then skinned); translucent ones after them, back to front
by distance from the camera, with depth writes off. Ties (concentric shells) keep tree order.

(a) the issue's repro: a translucent red cube in front of an opaque green one shows green
    through it whichever comes first in the entity list;
(b) a skinned model inside a translucent cube placed BEFORE it in the list shows through
    (the skinned pass used to run after every static entity, so it failed the depth test);
(c) two concentric translucent cubes (same centre, equal distance) blend in tree order;
(d) two translucent cubes at different distances blend far-under-near whatever the tree order.
"""
import os
import sys

import mcrfpy
from mcrfpy import automation
from _png import read_png

SHOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "_issue_763.png")
W, H = 160, 120
TOL = 0  # exact: the blends are 8-bit premultiplied "over"
failures = []


def viewport():
    global scenes
    scenes += 1
    scene = mcrfpy.Scene("s763_%d" % scenes)
    mcrfpy.current_scene = scene
    vp = mcrfpy.Viewport3D(pos=(0, 0), size=(W, H), render_resolution=(W, H), bg_color=(0, 0, 0))
    scene.children.append(vp)
    vp.enable_dither = False
    vp.ambient_color, vp.light_color = (255, 255, 255), (0, 0, 0)
    vp.camera_pos, vp.camera_target = (0, 0, 5), (0, 0, 0)
    vp.fog_near, vp.fog_far = 50, 90
    return vp


scenes = 0


def centre():
    automation.screenshot(SHOT)
    w, h, c, px = read_png(SHOT)
    i = ((H // 2) * w + W // 2) * c
    return tuple(px[i:i + 3])


def check(name, got, want):
    ok = all(abs(g - e) <= TOL for g, e in zip(got, want))
    print("%-44s got %-16s want %s  %s" % (name, got, want, "ok" if ok else "FAIL"))
    if not ok:
        failures.append(name)


def place(e, x, y, z):
    e.world_x, e.world_y, e.world_z = x, y, z


# (a) ------------------------------------------------------------------------------------
for translucent_first in (True, False):
    vp = viewport()
    front = mcrfpy.Entity3D(unlit=True, color=(255, 255, 255, 100))
    front.model = mcrfpy.Model3D.cube(1.0, color=(255, 0, 0))
    back = mcrfpy.Entity3D(unlit=True)
    back.model = mcrfpy.Model3D.cube(1.0, color=(0, 255, 0))
    for e in ((front, back) if translucent_first else (back, front)):
        vp.entities.append(e)
    place(front, 0, 0, 1.5)
    place(back, 0, 0, -1.0)
    back.scale = 3.0
    check("(a) translucent %s" % ("first" if translucent_first else "last"),
          centre(), (100, 155, 0))


# (b) ------------------------------------------------------------------------------------
def skinned_cube(half, color):
    vertices = [(x, y, z) for z in (-half, half) for y in (-half, half) for x in (-half, half)]
    # indices: bit0 = x, bit1 = y, bit2 = z; faces counter-clockwise seen from outside
    faces = [(0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5)]
    return mcrfpy.Model3D.from_mesh(vertices, faces, face_colors=[color] * 6, name="skinned",
                                    bones=[("root", -1)], joints=[(0,)] * 8,
                                    weights=[(1.0,)] * 8)


vp = viewport()
shell = mcrfpy.Entity3D(unlit=True, color=(255, 255, 255, 100))
shell.model = mcrfpy.Model3D.cube(1.0, color=(255, 0, 0))
inner = mcrfpy.Entity3D(unlit=True)
inner.model = skinned_cube(0.5, (0, 255, 0))
assert inner.model.bone_names == ("root",)
vp.entities.append(shell)          # the translucent shell first in the tree
vp.entities.append(inner)
place(shell, 0, 0, 0)
shell.scale = 3.0
place(inner, 0, 0, 0)
check("(b) skinned inside translucent shell", centre(), (100, 155, 0))
shell.visible = False
check("(b) skinned alone (sanity)", centre(), (0, 255, 0))


# (c) ------------------------------------------------------------------------------------
# 100/255 alpha over black: outer red -> (100, 0, 0); inner blue over it:
#   (0, 0, 100) + (1 - 100/255) * (100, 0, 0) = (61, 0, 100); the reverse order (100, 0, 61).
for outer_first in (True, False):
    vp = viewport()
    outer = mcrfpy.Entity3D(unlit=True, color=(255, 255, 255, 100))
    outer.model = mcrfpy.Model3D.cube(1.0, color=(255, 0, 0))
    inner = mcrfpy.Entity3D(unlit=True, color=(255, 255, 255, 100))
    inner.model = mcrfpy.Model3D.cube(1.0, color=(0, 0, 255))
    for e in ((outer, inner) if outer_first else (inner, outer)):
        vp.entities.append(e)
    place(outer, 0, 0, 0)
    outer.scale = 2.0
    place(inner, 0, 0, 0)
    check("(c) concentric, %s first" % ("outer" if outer_first else "inner"),
          centre(), (61, 0, 100) if outer_first else (100, 0, 61))


# (d) ------------------------------------------------------------------------------------
# Far blue drawn first, near red over it: (100, 0, 0) + (1 - 100/255) * (0, 0, 100) =
# (100, 0, 61). Tree order alone would give (61, 0, 100) when the near cube comes first.
for near_first in (True, False):
    vp = viewport()
    near = mcrfpy.Entity3D(unlit=True, color=(255, 255, 255, 100))
    near.model = mcrfpy.Model3D.cube(1.0, color=(255, 0, 0))
    far = mcrfpy.Entity3D(unlit=True, color=(255, 255, 255, 100))
    far.model = mcrfpy.Model3D.cube(1.0, color=(0, 0, 255))
    for e in ((near, far) if near_first else (far, near)):
        vp.entities.append(e)
    place(near, 0, 0, 1.5)
    place(far, 0, 0, -1.0)
    far.scale = 3.0
    check("(d) two distances, %s first" % ("near" if near_first else "far"),
          centre(), (100, 0, 61))

if os.path.exists(SHOT):
    os.remove(SHOT)

if failures:
    print("FAIL:", ", ".join(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
