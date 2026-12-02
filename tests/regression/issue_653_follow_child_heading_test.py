"""#653: Viewport3D.follow(child) put the camera behind the child's LOCAL yaw.

follow() places the camera `distance` behind the entity's heading. For a child the position
came from its world matrix, but the heading was its own `rotation`, which is relative to its
parent: following the cab of a truck turned 90 degrees put the camera beside the truck, not
behind it. The heading is the direction the entity's +Z axis points in the world.
"""
import math
import sys

import mcrfpy


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        sys.exit(1)


def near(a, b, tol=1e-3):
    return all(abs(p - q) <= tol for p, q in zip(a, b))


scene = mcrfpy.Scene("i653_follow")
vp = mcrfpy.Viewport3D(pos=(0, 0), size=(64, 64))
scene.children.append(vp)
scene.activate()

D, HEIGHT = 5.0, 3.0


def follow(e):
    vp.follow(e, distance=D, height=HEIGHT, smoothing=1.0)
    return tuple(vp.camera_pos)


# A truck facing +X (yaw 90); its cab is a child 5 ahead (local +Z), not turned itself.
truck = mcrfpy.Entity3D(viewport=vp, rotation=90.0)
truck.world_x, truck.world_y, truck.world_z = 10.0, 0.0, 0.0
cab = mcrfpy.Entity3D()
truck.children.append(cab)
cab.world_x, cab.world_y, cab.world_z = 0.0, 1.0, 5.0
wx, wy, wz = cab.to_world()
check(near((wx, wy, wz), (15.0, 1.0, 0.0)), "the cab is at world (15, 1, 0): %s" % ((wx, wy, wz),))

got = follow(cab)
check(near(got, (15.0 - D, 1.0 + HEIGHT, 0.0)),
      "camera behind the cab along world +X (its heading): %s" % (got,))

# The child turned another 90 on top of its parent: yaw 90 + 90 = 180, facing -Z.
cab.rotation = 90.0
got = follow(cab)
check(near(got, (15.0, 1.0 + HEIGHT, 0.0 + D)),
      "parent yaw 90 + child yaw 90 faces -Z: camera on the +Z side: %s" % (got,))

# A grandchild pitched straight up (nose up 90): its +Z points up; the camera goes behind
# the direction it faced before pitching (its parent's heading, -Z here).
gun = mcrfpy.Entity3D(pitch=90.0)
cab.children.append(gun)
got = follow(gun)
check(near(got, (15.0, 1.0 + HEIGHT, 0.0 + D)),
      "a child pitched 90 keeps the heading it pitched from: %s" % (got,))
gun.pitch = -90.0
got = follow(gun)
check(near(got, (15.0, 1.0 + HEIGHT, 0.0 + D)),
      "a child pitched -90 (nose down) keeps it too: %s" % (got,))

# A root is unchanged: behind its yaw.
for yaw in (0.0, 30.0, -120.0):
    truck.rotation = yaw
    r = math.radians(yaw)
    got = follow(truck)
    check(near(got, (10.0 - math.sin(r) * D, HEIGHT, -math.cos(r) * D)),
          "root yaw %s: camera behind it: %s" % (yaw, got))

print("PASS")
sys.exit(0)
