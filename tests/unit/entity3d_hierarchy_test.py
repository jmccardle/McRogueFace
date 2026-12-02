"""Entity3D.children / Entity3D.parent / Entity3D.to_world (#653).

A child's world_x/y/z, rotation, pitch, roll and scale are relative to its parent; its world
matrix is parent_world * T * Ry(yaw) * Rx(-pitch) * Rz(roll) * S. Checked here numerically
through to_world(), against an independent Python implementation of that product and against
hand-computed values. Also: membership (one owner, every add moves, cycles raise before any
change), identity (subclass instances come back as themselves), the navigation-grid refusals,
and animate() on a child's (local) properties.
"""
import math
import sys

import mcrfpy

E = mcrfpy.Entity3D


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        sys.exit(1)


def raises(exc, fn, *a, **k):
    try:
        fn(*a, **k)
    except exc as e:
        return str(e)
    return None


# --- an independent model of the transform (row-major 4x4 lists) --------------------------
def mul(a, b):
    return [[sum(a[r][k] * b[k][c] for k in range(4)) for c in range(4)] for r in range(4)]


def T(x, y, z):
    return [[1, 0, 0, x], [0, 1, 0, y], [0, 0, 1, z], [0, 0, 0, 1]]


def S(x, y, z):
    return [[x, 0, 0, 0], [0, y, 0, 0], [0, 0, z, 0], [0, 0, 0, 1]]


def RY(a):
    c, s = math.cos(a), math.sin(a)
    return [[c, 0, s, 0], [0, 1, 0, 0], [-s, 0, c, 0], [0, 0, 0, 1]]


def RX(a):
    c, s = math.cos(a), math.sin(a)
    return [[1, 0, 0, 0], [0, c, -s, 0], [0, s, c, 0], [0, 0, 0, 1]]


def RZ(a):
    c, s = math.cos(a), math.sin(a)
    return [[c, -s, 0, 0], [s, c, 0, 0], [0, 0, 1, 0], [0, 0, 0, 1]]


def local(e):
    sx, sy, sz = e.scale_x, e.scale_y, e.scale_z
    r = math.radians
    m = mul(T(e.world_x, e.world_y, e.world_z), RY(r(e.rotation)))
    m = mul(m, RX(-r(e.pitch)))
    m = mul(m, RZ(r(e.roll)))
    return mul(m, S(sx, sy, sz))


def world(e):
    m = local(e)
    p = e.parent
    while p is not None:
        m = mul(local(p), m)
        p = p.parent
    return m


def apply(m, p):
    v = (p[0], p[1], p[2], 1.0)
    return tuple(sum(m[r][k] * v[k] for k in range(4)) for r in range(3))


def close(a, b, eps=1e-4):
    return all(abs(x - y) <= eps for x, y in zip(a, b))


def place(e, x, y, z):
    e.world_x, e.world_y, e.world_z = x, y, z


# --- to_world on a root entity --------------------------------------------------------------
vp = mcrfpy.Viewport3D(pos=(0, 0), size=(100, 100))
vp.set_grid_size(16, 16)
car = E()
vp.entities.append(car)
place(car, 3.0, 1.0, 2.0)
check(close(car.to_world(), (3.0, 1.0, 2.0)), "root to_world() is its position: %s" % (car.to_world(),))
car.rotation = 90
check(close(car.to_world((0, 0, 1)), (4.0, 1.0, 2.0)),
      "root yaw 90: local +Z (forward) is world +X: %s" % (car.to_world((0, 0, 1)),))
check(close(car.to_world(point=[1, 0, 0]), (3.0, 1.0, 1.0)), "root yaw 90: local +X is world -Z")
check(raises(ValueError, car.to_world, (0, float("nan"), 0)) is not None, "to_world rejects nan")
check(raises(TypeError, car.to_world, (0, 0)) is not None, "to_world needs 3 components")

# --- yaw-only composition -------------------------------------------------------------------
wheel = E()
car.children.append(wheel)
place(wheel, 1.0, 0.0, 0.0)  # local: one unit to the car's right... (+X local)
check(wheel.parent is car, "wheel.parent is car")
check(wheel.viewport is vp, "a child's viewport is its root's viewport")
check(len(vp.entities) == 1 and wheel not in vp.entities, "a child is not in viewport.entities")
check(close(wheel.to_world(), (3.0, 1.0, 1.0)), "yaw-only: child at local (1,0,0) of a car yawed 90 is world (3,1,1): %s"
      % (wheel.to_world(),))
check(close(wheel.to_world(), apply(world(wheel), (0, 0, 0))), "yaw-only matches the model")
check(wheel.world_pos == (1.0, 0.0, 0.0), "world_pos of a child stays local: %s" % (wheel.world_pos,))

# --- pitch/roll, scale, depth 3 -------------------------------------------------------------
car.pitch, car.roll = 20, -35
wheel.rotation, wheel.pitch, wheel.roll = 30, 10, 50
wheel.scale = (2.0, 0.5, 3.0)
for pt in ((0, 0, 0), (1, 0, 0), (0, 1, 0), (0.3, -0.7, 2.0)):
    got = wheel.to_world(pt)
    want = apply(world(wheel), pt)
    check(close(got, want), "pitch/roll+scale depth 2 at %s: %s vs %s" % (pt, got, want))

car.scale = (1.5, 2.0, 0.5)
hub = E()
wheel.children.append(hub)
place(hub, 0.0, 0.5, -1.0)
hub.rotation, hub.pitch, hub.roll = -70, 45, 5
hub.scale = 0.25
for pt in ((0, 0, 0), (1, 2, 3), (-0.5, 0.25, 4)):
    got = hub.to_world(pt)
    want = apply(world(hub), pt)
    check(close(got, want), "depth 3 at %s: %s vs %s" % (pt, got, want))
check(hub.viewport is vp, "depth-3 child reports the root's viewport")

# Scale composes: a parent scaled 2x places its child twice as far.
p2, c2 = E(), E()
p2.children.append(c2)
p2.scale = 2.0
place(c2, 1.0, 0.0, 0.0)
check(close(c2.to_world(), (2.0, 0.0, 0.0)), "parent scale 2 doubles the child's offset: %s" % (c2.to_world(),))
check(p2.viewport is None and c2.viewport is None, "a detached tree has no viewport")

# --- membership -----------------------------------------------------------------------------
a, b, c = E(), E(), E()
vp.entities.append(a)
a.children.append(b)
b.children.append(c)
check(raises(ValueError, a.children.append, a) is not None, "adding an entity to its own children raises")
msg = raises(ValueError, c.children.append, a)
check(msg is not None, "adding an ancestor to a descendant raises: %s" % msg)
check(a.parent is None and a in vp.entities and c.parent is b and b.parent is a,
      "nothing changed after the failed cycle add")
check(raises(ValueError, b.children.extend, [E(), a]) is not None, "extend with an ancestor raises")
check(len(b.children) == 1, "a failed extend changed nothing (len %d)" % len(b.children))

# every add moves
vp.entities.append(c)  # child -> viewport
check(c.parent is None and c in vp.entities and len(b.children) == 0, "child appended to viewport.entities leaves its parent")
a.children.append(c)   # viewport -> child
check(c.parent is a and c not in vp.entities, "root appended to children leaves viewport.entities")
b.children.append(c)   # child of a -> child of b
check(c.parent is b and len(a.children) == 1 and list(a.children) == [b], "re-parenting moves")
b.children.append(c)   # same list: moves to the end, never twice
check(len(b.children) == 1, "appending twice keeps one membership")
check(raises(ValueError, b.children.extend, [c, c]) is not None, "extend with a duplicate raises")
d = E()
b.children.append(d)
b.children.append(c)
check(list(b.children) == [d, c], "append of a member moves it to the end")

# collection operations
check(b.children is b.children, "children is the same collection object each time")
check(len(b.children) == 2 and b.children[0] is d and b.children[-1] is c, "len / indexing")
check(c in b.children and a not in b.children, "contains")
c.name = "hook"
check(b.children.find("hook") is c, "find")
b.children.remove(c)
check(c.parent is None and c.viewport is None and len(b.children) == 1, "remove detaches")
check(raises(ValueError, b.children.remove, c) is not None, "remove of a non-member raises")
b.children.append(c)
got = b.children.pop()
check(got is c and c.parent is None, "pop detaches and returns the entity")
b.children.extend([c, E()])
check(len(b.children) == 3 and c.parent is b, "extend")
b.children.clear()
check(len(b.children) == 0 and c.parent is None and d.parent is None, "clear detaches all")

# removing a parent from the viewport takes its subtree with it
x, y = E(), E()
vp.entities.append(x)
x.children.append(y)
vp.entities.remove(x)
check(y.parent is x and x.viewport is None and y.viewport is None, "removed root keeps its subtree; no viewport")
vp.entities.append(x)
check(y.viewport is vp, "re-added root brings the subtree back")

# --- identity -------------------------------------------------------------------------------
class Wheel(mcrfpy.Entity3D):
    pass


w = Wheel()
w.tag = "front-left"
car.children.append(w)
wid = id(w)
del w
got = car.children[-1]
check(type(got) is Wheel and id(got) == wid and got.tag == "front-left",
      "subclass identity survives in children (%s)" % type(got).__name__)
check(car.children[-1] is got and list(car.children)[-1] is got, "children[i] is the same wrapper")
check(got.parent is car, "parent returns the same wrapper")

class Car(mcrfpy.Entity3D):
    pass

truck = Car()
vp.entities.append(truck)
part = E()
truck.children.append(part)
del truck
check(type(part.parent) is Car, "parent keeps its subclass")

# --- nav grid refusals ----------------------------------------------------------------------
kid = car.children[0]
for name, fn in (("path_to", lambda: kid.path_to(1, 1)),
                 ("follow_path", lambda: kid.follow_path([(1, 1)])),
                 ("teleport", lambda: kid.teleport(1, 1)),
                 ("update_visibility", lambda: kid.update_visibility()),
                 ("at", lambda: kid.at(1, 1))):
    msg = raises(RuntimeError, fn)
    check(msg is not None and "child" in msg, "%s on a child raises RuntimeError: %s" % (name, msg))
for attr in ("grid_pos", "pos"):
    msg = raises(RuntimeError, setattr, kid, attr, (1, 1))
    check(msg is not None, "assigning %s on a child raises: %s" % (attr, msg))
    msg = raises(RuntimeError, getattr, kid, attr)
    check(msg is not None, "reading %s of a child raises: %s" % (attr, msg))
check("child" in repr(kid), "repr of a child says so: %r" % kid)

# A child appended keeps its local placement; a pending path is dropped.
r = E()
vp.entities.append(r)
r.follow_path([(1, 0), (2, 0)])
check(r.is_moving, "root follows a path")
car.children.append(r)
check(not r.is_moving, "becoming a child drops the path")

# --- animate on a child (local values) ------------------------------------------------------
arm = E()
car.children.append(arm)
arm.animate("rotation", 90.0, 0.1)
arm.animate("world_x", 2.0, 0.1)
for _ in range(10):
    mcrfpy.step(0.05)
check(abs(arm.rotation - 90.0) < 1e-3 and abs(arm.world_x - 2.0) < 1e-3,
      "animate drives the child's local values (%s, %s)" % (arm.rotation, arm.world_x))
check(close(arm.to_world(), apply(world(arm), (0, 0, 0))), "animated child's to_world follows")

# --- parent is read-only --------------------------------------------------------------------
check(raises(AttributeError, setattr, arm, "parent", None) is not None, "parent is read-only")

print("PASS")
sys.exit(0)
