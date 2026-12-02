"""Entity3D children draw where the transform math says (#653).

* A child cube of a parent cube draws the same pixels as a second ROOT entity placed at the
  child's world transform (computed here by hand), at yaw 0 and after the parent turns 90 deg;
  and the child's pixels move when the parent turns.
* visible=False on the parent hides its subtree; on the child only the child.
* Culling is per entity, by world-space bounds: a parent far outside the view does not take
  a child that reaches into the view (a long boom) with it.

Needs 3D capture in automation.screenshot() (#585 / #606).
"""
import os
import sys

import mcrfpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _vp3d_pixels import make_viewport, shot, mask_bbox, W, H, px, check  # noqa: E402

FLAT = dict(light_color=(0, 0, 0), ambient_color=(255, 255, 255))
CAM = (0.0, 6.0, 10.0)
cube = mcrfpy.Model3D.cube(1.0)
RED = mcrfpy.Color(255, 0, 0)
n = [0]


def viewport():
    n[0] += 1
    vp = make_viewport("hpx%d" % n[0], CAM, (0.0, 0.0, 0.0), **FLAT)
    vp.add_layer("empty")
    return vp


def root(vp, pos, rotation=0.0, color=None):
    e = mcrfpy.Entity3D(rotation=rotation)
    vp.entities.append(e)
    e.model = cube
    if color is not None:
        e.color = color
    e.world_x, e.world_y, e.world_z = pos
    return e


def same(a, b):
    return [(x, y) for y in range(H) for x in range(W)
            if max(abs(p - q) for p, q in zip(px(a, x, y), px(b, x, y))) > 2]


def red_bbox(img):
    pts = [(x, y) for y in range(H) for x in range(W)
           if px(img, x, y)[0] > 100 and px(img, x, y)[1] < 60]
    if not pts:
        return None
    xs, ys = [p[0] for p in pts], [p[1] for p in pts]
    return (min(xs), min(ys), max(xs), max(ys))


# A child at local (2, 0, 0): world = parent_pos + Ry(yaw) (2, 0, 0); its yaw adds the parent's.
PARENT = (0.0, 0.5, 0.0)
for yaw, child_world in ((0.0, (2.0, 0.5, 0.0)), (90.0, (0.0, 0.5, -2.0))):
    vp = viewport()
    car = root(vp, PARENT, rotation=yaw)
    kid = mcrfpy.Entity3D(rotation=15.0)
    car.children.append(kid)
    kid.model = cube
    kid.color = RED
    kid.world_x, kid.world_y, kid.world_z = 2.0, 0.0, 0.0
    a = shot()

    vp2 = viewport()
    root(vp2, PARENT, rotation=yaw)
    root(vp2, child_world, rotation=yaw + 15.0, color=RED)
    b = shot()

    bb, pts = mask_bbox(a, 1)
    check(bb is not None and len(pts) > 100, "yaw %s: something drawn (%d px)" % (yaw, len(pts)))
    rb_a, rb_b = red_bbox(a), red_bbox(b)
    check(rb_a is not None, "yaw %s: the child is drawn (red box %s)" % (yaw, rb_a))
    check(rb_a == rb_b, "yaw %s: child box %s == hand-placed root box %s" % (yaw, rb_a, rb_b))
    d = same(a, b)
    check(not d, "yaw %s: identical pixels to the hand-placed scene (%d differ, e.g. %s)" % (yaw, len(d), d[:3]))
    if yaw == 0.0:
        before = rb_a

check(rb_a != before, "the child's pixels move when the parent turns: %s -> %s" % (before, rb_a))

# visible: parent hides the subtree; a child alone hides only itself.
vp = viewport()
car = root(vp, PARENT)
kid = mcrfpy.Entity3D()
car.children.append(kid)
kid.model = cube
kid.color = RED
kid.world_x = 2.0
img = shot()
check(red_bbox(img) is not None and mask_bbox(img, 1)[0] is not None, "parent and child drawn")
car.visible = False
img = shot()
check(mask_bbox(img, 1)[0] is None, "hidden parent hides its subtree (nothing drawn)")
car.visible = True
kid.visible = False
img = shot()
check(red_bbox(img) is None and mask_bbox(img, 1)[0] is not None, "hidden child: only the parent drawn")

# Culling: the parent is far outside the view; its child (a boom tip) is at the centre.
vp = viewport()
crane = root(vp, (60.0, 0.5, 0.0))
tip = mcrfpy.Entity3D()
crane.children.append(tip)
tip.model = cube
tip.color = RED
tip.world_x = -60.0
check(abs(tip.to_world()[0]) < 1e-4, "the tip is at world x=0: %s" % (tip.to_world(),))
img = shot()
rb = red_bbox(img)
check(rb is not None and rb[0] < W // 2 < rb[2], "a child in view is drawn although its parent is culled: %s" % (rb,))
bb, _ = mask_bbox(img, 1)
check(bb == rb, "only the child is drawn (the parent is out of view): all %s red %s" % (bb, rb))

print("PASS")
sys.exit(0)
