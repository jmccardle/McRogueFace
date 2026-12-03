"""#620: add_mesh returns a MeshInstance handle with a stable id that can be moved,
recoloured, hidden and removed; removing one never shifts another's id; stale handles
and ids raise; clear_meshes invalidates every id.

Pixel checks need 3D capture in automation.screenshot() (#585 / #606)."""
import os
import sys

import mcrfpy

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "unit"))
from _vp3d_pixels import make_viewport, shot, px, lit, W, H  # noqa: E402

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def raises(exc, fn, *a, **kw):
    try:
        fn(*a, **kw)
    except exc as e:
        return str(e) or exc.__name__
    except Exception:
        return None
    return None


cube = mcrfpy.Model3D.cube(1.0)

# ---------------------------------------------------------------- API, no pixels
vp0 = mcrfpy.Viewport3D(pos=(0, 0), size=(160, 120))
layer = vp0.add_layer("props")
check(isinstance(mcrfpy.MeshInstance, type), "mcrfpy.MeshInstance is a type")
check(raises(TypeError, mcrfpy.MeshInstance) is not None, "MeshInstance cannot be constructed directly")

m1 = layer.add_mesh(cube, pos=(1.0, 0.0, 1.0))
m2 = layer.add_mesh(cube, pos=(2.0, 0.0, 2.0), rotation=90.0, scale=2.0,
                    color=(255, 0, 0), pitch=10.0, roll=-5.0)
m3 = vp0.add_mesh("props", cube, pos=(3.0, 0.0, 3.0))
check(all(isinstance(m, mcrfpy.MeshInstance) for m in (m1, m2, m3)), "add_mesh returns MeshInstance (both forms)")
ids = [m1.id, m2.id, m3.id]
check(len(set(ids)) == 3 and all(isinstance(i, int) for i in ids), f"distinct int ids: {ids}")
check(m1.layer is layer, "handle.layer is the layer")
check(m1.model is cube, "handle.model is the model")
check(m2.pos == (2.0, 0.0, 2.0), f"pos read back: {m2.pos}")
check(m2.rotation == 90.0 and m2.pitch == 10.0 and m2.roll == -5.0, "angles read back in degrees")
check(m2.scale == (2.0, 2.0, 2.0), f"uniform scale reads as a tuple: {m2.scale}")
check(m2.color == mcrfpy.Color(255, 0, 0), f"color read back: {m2.color}")
check(m1.color is None, "untinted instance: color None")
check(m1.visible is True, "visible defaults True")

# the same instance through layer.mesh(id): equal, hashable, not necessarily identical
check(layer.mesh(m2.id) == m2, "layer.mesh(id) == the handle add_mesh returned")
check(hash(layer.mesh(m2.id)) == hash(m2), "equal handles hash equal")
check(layer.mesh(m1.id) != m2, "different instances are unequal")

# writable properties
m1.pos = (5.0, 1.0, -2.0)
check(m1.pos == (5.0, 1.0, -2.0), "pos writable")
m1.rotation = 45.0; m1.pitch = 30.0; m1.roll = 15.0
check((m1.rotation, m1.pitch, m1.roll) == (45.0, 30.0, 15.0), "rotation/pitch/roll writable")
m1.scale = (1.0, 2.0, 3.0)
check(m1.scale == (1.0, 2.0, 3.0), "per-axis scale writable")
m1.scale = 0.5
check(m1.scale == (0.5, 0.5, 0.5), "uniform scale writable")
m1.color = "blue"
check(m1.color == mcrfpy.Color(0, 0, 255), "color writable (name)")
m1.color = None
check(m1.color is None, "color None removes the tint")
m1.visible = False
check(m1.visible is False, "visible writable")
m1.visible = True
check(raises(ValueError, setattr, m1, "rotation", float("nan")) is not None, "rotation rejects NaN")
check(raises(TypeError, setattr, m1, "pos", (1.0, 2.0)) is not None, "pos needs 3 components")
check(raises(ValueError, setattr, m1, "color", 7) is not None, "color rejects an int (as Color(7) does)")
check(raises(AttributeError, setattr, m1, "id", 99) is not None, "id is read-only")
check(m1.pos == (5.0, 1.0, -2.0), "rejected writes leave the instance as it was")

# remove the middle one: the others keep their ids and their data
check(m2.remove() is None, "remove() returns None")
check(layer.mesh_count == 2, "mesh_count drops to 2")
check(layer.mesh(m1.id).pos == (5.0, 1.0, -2.0), "first instance still addressable, data intact")
check(layer.mesh(m3.id).pos == (3.0, 0.0, 3.0), "third instance still addressable, data intact")
m3.pos = (4.0, 0.0, 4.0)
check(layer.mesh(ids[2]).pos == (4.0, 0.0, 4.0), "third instance still writable after middle removal")

# stale handle / id
check(raises(ValueError, getattr, m2, "pos") is not None, "stale handle: reading raises ValueError")
check(raises(ValueError, setattr, m2, "pos", (0.0, 0.0, 0.0)) is not None, "stale handle: writing raises ValueError")
check(raises(ValueError, m2.remove) is not None, "stale handle: remove() raises ValueError")
check(raises(ValueError, layer.mesh, ids[1]) is not None, "stale id: layer.mesh raises ValueError")
check(raises(ValueError, layer.mesh, 123456) is not None, "unknown id raises ValueError")
check(m2.id == ids[1], "a stale handle still reports its id")
m4 = layer.add_mesh(cube, pos=(0.0, 0.0, 0.0))
check(m4.id not in ids, "ids are never reused")

# clear_meshes invalidates all
layer.clear_meshes()
check(layer.mesh_count == 0, "cleared")
for m in (m1, m3, m4):
    check(raises(ValueError, getattr, m, "visible") is not None, f"id {m.id} invalid after clear_meshes")
m5 = layer.add_mesh(cube, pos=(0.0, 0.0, 0.0))
check(m5.id not in ids + [m4.id], "ids after clear are new")
check(raises(ValueError, layer.mesh, m1.id) is not None, "old id stays invalid after new adds")

# a handle keeps working when its layer is removed from the viewport (the layer lives on)
vp0.remove_layer("props")
m5.pos = (1.0, 1.0, 1.0)
check(m5.pos == (1.0, 1.0, 1.0) and m5.layer is layer, "handle of a detached layer still works")

# ---------------------------------------------------------------- pixels
# Camera at the origin looking down +Z; three cubes side by side at z = 20.
vp = make_viewport("i620", (0, 0, 0), (0, 0, 20))
L = vp.add_layer("props")
xs = (-5.0, 0.0, 5.0)
red, green, blue = (255, 0, 0), (0, 255, 0), (0, 0, 255)
a = L.add_mesh(cube, pos=(xs[0], 0.0, 20.0), scale=3.0, color=red)
b = L.add_mesh(cube, pos=(xs[1], 0.0, 20.0), scale=3.0, color=green)
c = L.add_mesh(cube, pos=(xs[2], 0.0, 20.0), scale=3.0, color=blue)

img = shot()
# find which screen side +x lands on from the red / blue cubes
left_c, right_c = px(img, W // 2 - 26, H // 2), px(img, W // 2 + 26, H // 2)
mid = px(img, W // 2, H // 2)
check(mid[1] > 100 and mid[0] < 30 and mid[2] < 30, f"middle cube is green: {mid}")
check(lit(left_c) and lit(right_c), f"side cubes lit: {left_c} {right_c}")
red_side = W // 2 - 26 if left_c[0] > 100 else W // 2 + 26
blue_side = W - red_side

# remove the middle one: the middle goes dark, the sides are untouched
b.remove()
img = shot()
check(not lit(px(img, W // 2, H // 2)), f"removed middle cube is gone: {px(img, W // 2, H // 2)}")
check(px(img, red_side, H // 2)[0] > 100, "red cube still drawn after the middle was removed")
check(px(img, blue_side, H // 2)[2] > 100, "blue cube still drawn after the middle was removed")

# move: the red cube to the centre
a.pos = (0.0, 0.0, 20.0)
img = shot()
cm = px(img, W // 2, H // 2)
check(cm[0] > 100 and cm[1] < 30 and cm[2] < 30, f"moved red cube now in the middle: {cm}")
check(not lit(px(img, red_side, H // 2)), "and gone from its old place")

# recolour
a.color = (255, 255, 0)
cm = px(shot(), W // 2, H // 2)
check(cm[0] > 100 and cm[1] > 100 and cm[2] < 30, f"recoloured cube is yellow: {cm}")

# hide / show
a.visible = False
img = shot()
check(not lit(px(img, W // 2, H // 2)), "hidden cube is not drawn")
check(px(img, blue_side, H // 2)[2] > 100, "hiding one leaves the others")
a.visible = True
check(lit(px(shot(), W // 2, H // 2)), "shown again")

# layer.visible hides the whole layer
L.visible = False
img = shot()
check(not lit(px(img, W // 2, H // 2)) and not lit(px(img, blue_side, H // 2)), "layer.visible=False hides every instance")
L.visible = True

# clear_meshes: nothing drawn
L.clear_meshes()
img = shot()
check(not lit(px(img, W // 2, H // 2)) and not lit(px(img, blue_side, H // 2)), "clear_meshes leaves nothing drawn")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
