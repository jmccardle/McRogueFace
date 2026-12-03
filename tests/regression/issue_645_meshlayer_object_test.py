"""#645: Viewport3D mesh layers are MeshLayer objects, not dicts with a raw layer_ptr.

Mirrors the 2D layer model (Grid.add_layer(layer) / layer(name) / layers / remove_layer):
a MeshLayer can be built standalone and attached later, a removed layer keeps working
as a standalone object, and the viewport hands back the same wrapper every time."""
import gc
import sys

import mcrfpy

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def raises(exc, fn, *a, **kw):
    try:
        fn(*a, **kw)
    except exc as e:
        return str(e)
    except Exception as e:  # wrong exception type
        return None
    return None


vp = mcrfpy.Viewport3D(pos=(0, 0), size=(160, 120))

# --- type exists, dict and old helpers are gone --------------------------------
check(isinstance(mcrfpy.MeshLayer, type), "mcrfpy.MeshLayer is a type")
check(not hasattr(vp, "get_layer"), "get_layer removed (layer() replaces it)")
check(not hasattr(vp, "layer_count"), "layer_count removed (len(vp.layers) replaces it)")
check(vp.layers == (), "a new viewport has no layers")

# --- string form: get-or-create, returns the object ---------------------------
a = vp.add_layer("a", z_index=2)
check(isinstance(a, mcrfpy.MeshLayer), "add_layer(name) returns a MeshLayer")
check(not isinstance(a, dict), "not a dict")
check(not hasattr(a, "layer_ptr"), "no layer_ptr attribute")
check(a.name == "a" and a.z_index == 2, "name/z_index from add_layer")
check(vp.add_layer("a") is a, "add_layer(name) on an existing name returns that layer")
check(a.z_index == 2, "add_layer(name) without z_index leaves an existing layer's z_index")
check(vp.add_layer("a", z_index=9) is a and a.z_index == 9,
      f"add_layer(name, z_index=9) on an existing layer sets its z_index (got {a.z_index})")
check(vp.add_layer("a", z_index=2) is a and a.z_index == 2, "and back")
check(raises(TypeError, vp.add_layer, "a", z_index="x") is not None and a.z_index == 2,
      "a bad z_index raises and changes nothing")
check(vp.layer("a") is vp.layer("a"), "vp.layer('a') is vp.layer('a')")
check(vp.layer("a") is a, "vp.layer returns the same wrapper add_layer returned")
check(vp.layer("missing") is None, "unknown name -> None")
check(a.viewport is vp, "layer.viewport is the viewport")
check(raises(AttributeError, setattr, a, "name", "b") is not None, "name is read-only")

# identity survives dropping every Python reference while the viewport holds it
aid = id(a)
del a
gc.collect()
a = vp.layer("a")
check(isinstance(a, mcrfpy.MeshLayer) and a.name == "a", "layer still reachable after dropping wrapper")

# --- live properties ------------------------------------------------------------
check(a.vertex_count == 0 and a.mesh_count == 0, "empty layer: 0 vertices, 0 meshes")
hm = mcrfpy.HeightMap((10, 10))
hm.fill(0.5)
n = a.build_terrain(hm, y_scale=2.0, cell_size=1.0)
check(n == 9 * 9 * 6, f"build_terrain returns vertex count ({n})")
check(a.vertex_count == 9 * 9 * 6, "vertex_count is live after build_terrain")
# the viewport-level name form still works and is seen through the object
n2 = vp.build_terrain("a", mcrfpy.HeightMap((5, 5)), y_scale=1.0, cell_size=1.0)
check(a.vertex_count == n2 == 4 * 4 * 6, "vp.build_terrain(name) is visible on the object")
r = mcrfpy.HeightMap((5, 5)); r.fill(1.0)
g = mcrfpy.HeightMap((5, 5)); g.fill(0.0)
b = mcrfpy.HeightMap((5, 5)); b.fill(0.0)
check(a.apply_terrain_colors(r, g, b) is None, "layer.apply_terrain_colors works")
check(raises(TypeError, a.build_terrain, "not a heightmap") is not None, "build_terrain type-checks")

cube = mcrfpy.Model3D.cube(1.0)
m = a.add_mesh(cube, pos=(1.0, 0.0, 1.0))
check(a.mesh_count == 1, "mesh_count is live after add_mesh")
vp.add_mesh("a", cube, pos=(2.0, 0.0, 2.0))
check(a.mesh_count == 2, "vp.add_mesh(name) is visible on the object")
a.clear_meshes()
check(a.mesh_count == 0, "clear_meshes empties the layer")

a.z_index = 7
check(vp.layer("a").z_index == 7, "z_index is writable")
check(a.visible is True, "visible defaults True")
a.visible = False
check(a.visible is False, "visible is writable")
a.visible = True
check(raises(TypeError, setattr, a, "z_index", "x") is not None, "z_index rejects non-int")

# --- standalone construction, attach later ------------------------------------
s = mcrfpy.MeshLayer(name="standalone", z_index=-1)
check(s.viewport is None, "standalone layer has no viewport")
check(s.build_terrain(hm, y_scale=1.0, cell_size=1.0) == 9 * 9 * 6, "standalone layer builds terrain")
s.add_mesh(cube, pos=(0.0, 0.0, 0.0))
check(s.mesh_count == 1, "standalone layer holds meshes")
check(vp.add_layer(s) is s, "add_layer(layer) returns the layer")
check(s.viewport is vp, "attached layer reports its viewport")
check(vp.layer("standalone") is s, "vp.layer finds the user's own object")
check(vp.add_layer(s) is s, "re-adding the same layer is a no-op")

# layers: tuple sorted by z_index, same objects
layers = vp.layers
check(isinstance(layers, tuple), "layers is a tuple")
check([l.name for l in layers] == ["standalone", "a"], f"layers sorted by z_index: {[l.name for l in layers]}")
check(layers[0] is s and layers[1] is a, "layers holds the same wrappers")

# viewport= constructor kwarg attaches
k = mcrfpy.MeshLayer(name="kw", viewport=vp)
check(k.viewport is vp and vp.layer("kw") is k, "MeshLayer(viewport=vp) attaches")

# a layer belongs to one viewport
vp2 = mcrfpy.Viewport3D(pos=(0, 0), size=(160, 120))
msg = raises(ValueError, vp2.add_layer, s)
check(msg is not None and "another Viewport3D" in msg, f"attaching to a second viewport raises ValueError ({msg})")
check(s.viewport is vp, "failed attach leaves the layer where it was")

# same-named layer replaces the old one (2D semantics)
dup = mcrfpy.MeshLayer(name="kw")
vp.add_layer(dup)
check(vp.layer("kw") is dup, "same-named layer replaces the existing one")
check(k.viewport is None, "the evicted layer is detached")

# viewport setter moves / detaches
k.viewport = vp2
check(vp2.layer("kw") is k and k.viewport is vp2, "layer.viewport = vp2 attaches")
k.viewport = None
check(vp2.layer("kw") is None and k.viewport is None, "layer.viewport = None detaches")
check(raises(TypeError, setattr, k, "viewport", 5) is not None, "viewport setter type-checks")

# --- remove_layer: 2D return/raise behaviour ------------------------------------
check(vp.remove_layer("standalone") is None, "remove_layer(name) returns None")
check(vp.layer("standalone") is None, "removed by name")
check(s.viewport is None, "removed layer is detached")
# a removed layer keeps working as a standalone object (shared ownership)
check(s.vertex_count == 9 * 9 * 6 and s.mesh_count == 1, "removed layer keeps its geometry")
s.add_mesh(cube, pos=(0.0, 0.0, 0.0))
check(s.mesh_count == 2, "removed layer still accepts meshes")
msg = raises(KeyError, vp.remove_layer, "standalone")
check(msg is not None, "remove_layer(unknown name) raises KeyError")
check(vp.remove_layer(s) is None, "remove_layer(layer not attached here) is a no-op")
check(vp.remove_layer(dup) is None and vp.layer("kw") is None, "remove_layer(layer) removes it")
check(raises(TypeError, vp.remove_layer, 5) is not None, "remove_layer(5) raises TypeError")
check(raises(TypeError, vp.add_layer, 5) is not None, "add_layer(5) raises TypeError")

# name-taking viewport methods on an unknown layer
check(raises(ValueError, vp.clear_meshes, "nope") is not None, "clear_meshes(unknown) raises ValueError")
check(raises(ValueError, vp.apply_terrain_colors, "nope", r, g, b) is not None,
      "apply_terrain_colors(unknown) raises ValueError")

# --- the viewport dies, the layer survives --------------------------------------
lone = vp2.add_layer("lone")
lone.add_mesh(cube, pos=(0.0, 0.0, 0.0))
del vp2
gc.collect()
check(lone.viewport is None, "layer outliving its viewport reports viewport None")
check(lone.mesh_count == 1, "and keeps working")

# an empty name cannot be looked up again, so the name forms refuse it
check(raises(ValueError, vp.add_layer, "") is not None, "add_layer('') raises ValueError")
check(raises(ValueError, vp.add_mesh, "", cube, (0.0, 0.0, 0.0)) is not None, "add_mesh('', ...) raises ValueError")
check(raises(ValueError, vp.build_terrain, "", hm) is not None, "build_terrain('', ...) raises ValueError")
before = len(vp.layers)
check(raises(ValueError, vp.build_terrain, "fresh", mcrfpy.HeightMap((1, 1))) is not None,
      "build_terrain with a 1x1 heightmap raises ValueError")
check(len(vp.layers) == before and vp.layer("fresh") is None, "a rejected build_terrain makes no layer")

# repr says what it is
check("MeshLayer" in repr(a) and "'a'" in repr(a), f"repr: {repr(a)}")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
