"""Entity3D hierarchy and the cycle collector (#653, the #441 / #443 rules).

* A child's wrapper is pinned while a parent owns it, so a subclass instance survives.
* A detached parent dropped by Python frees its whole subtree.
* A cycle parent -> child wrapper -> closure -> parent wrapper is collected.
* A callback on a child of a viewport-owned parent survives gc.collect().
"""
import gc
import sys
import weakref

import mcrfpy


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        sys.exit(1)


class Part(mcrfpy.Entity3D):
    pass


# 1. Dropping a detached parent frees the subtree (no cycle involved).
p = Part()
kid = Part()
grandkid = Part()
p.children.append(kid)
kid.children.append(grandkid)
refs = [weakref.ref(o) for o in (p, kid, grandkid)]
del kid, grandkid
check(all(r() is not None for r in refs), "children are kept alive by their parent")
del p
check(all(r() is None for r in refs), "dropping the parent frees the subtree (refcount only)")

# 2. A cycle through a child's callback: parent -> child (pin) -> closure -> parent.
p = Part()
kid = Part()
p.children.append(kid)
kid.on_anim_complete = lambda e, clip, p=p: p
refs = [weakref.ref(p), weakref.ref(kid)]
del p, kid
gc.collect()
check(all(r() is None for r in refs), "a cycle through a child's callback is collected")

# 2b. The same cycle two levels deep, through a plain middle entity.
p = Part()
mid = mcrfpy.Entity3D()
leaf = Part()
p.children.append(mid)
mid.children.append(leaf)
leaf.on_anim_complete = lambda e, clip, p=p: p
refs = [weakref.ref(p), weakref.ref(leaf)]
del p, mid, leaf
gc.collect()
check(all(r() is None for r in refs), "a cycle through a grandchild's callback is collected")

# 3. A callback on a child of a viewport-owned parent survives gc.collect().
scene = mcrfpy.Scene("hier_gc")
vp = mcrfpy.Viewport3D(pos=(0, 0), size=(64, 64))
scene.children.append(vp)
vp.set_grid_size(4, 4)
car = Part()
vp.entities.append(car)
wheel = Part()
car.children.append(wheel)
hits = []
wheel.on_anim_complete = lambda e, clip: hits.append(clip)
wref = weakref.ref(wheel)
del car, wheel, vp
for _ in range(3):
    gc.collect()
w = wref()
check(w is not None and type(w) is Part, "the child's wrapper survives gc.collect()")
cb = w.on_anim_complete
check(callable(cb), "its callback survives gc.collect()")
cb(w, "spin")
check(hits == ["spin"], "the callback still works (closure intact)")

# 4. Removing a parent from the viewport, then dropping it, frees the subtree.
vp = scene.children[0]
car = vp.entities[0]
refs = [weakref.ref(car), weakref.ref(car.children[0])]
del w, cb
vp.entities.remove(car)
del car
gc.collect()
check(all(r() is None for r in refs), "a removed parent and its subtree are freed")

print("PASS")
sys.exit(0)
