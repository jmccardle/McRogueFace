"""#621 / #622 / #652 / #654: Model3D.from_mesh, cylinder, cone, Model3D.texture and
Entity3D.unlit -- the API, its counts and bounds, and every validation error.

No drawing here (see model3d_from_mesh_pixel_test.py for what is drawn)."""
import math
import sys

import mcrfpy

M = mcrfpy.Model3D
failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def raises(exc, fn, *words):
    """fn() raises exc, and its message contains every word in `words`."""
    try:
        fn()
    except exc as e:
        text = str(e)
        missing = [w for w in words if w not in text]
        check(not missing, "%s(%r) names %s" % (exc.__name__, text, words))
        return
    except Exception as e:  # noqa: BLE001
        check(False, "expected %s, got %s: %s" % (exc.__name__, type(e).__name__, e))
        return
    check(False, "expected %s, nothing raised" % exc.__name__)


QUAD_V = [(-1, -1, 0), (1, -1, 0), (1, 1, 0), (-1, 1, 0)]
TETRA_V = [(0, 1, 0), (-1, -1, 1), (1, -1, 1), (0, -1, -1)]
TETRA_F = [(0, 1, 2), (0, 2, 3), (0, 3, 1), (1, 3, 2)]

# --- counts, bounds, name, submeshes -------------------------------------------------------
tri = M.from_mesh([(0, 0, 0), (1, 0, 0), (0, 1, 0)], [(0, 1, 2)])
check(tri.vertex_count == 3 and tri.triangle_count == 1, "one triangle: 3 verts, 1 tri")
check(tri.bounds == ((0.0, 0.0, 0.0), (1.0, 1.0, 0.0)), "triangle bounds %s" % (tri.bounds,))
check(tri.name == "mesh" and tri.mesh_count == 1, "default name 'mesh', one submesh")
check(tri.texture is None, "no texture by default")

quad = M.from_mesh(QUAD_V, [(0, 1, 2, 3)], name="card")
check(quad.vertex_count == 4 and quad.triangle_count == 2, "a quad face: 4 verts, 2 tris (fan)")
check(quad.name == "card", "name= is the model's name")

hexa = M.from_mesh([(math.cos(a * math.pi / 3), 0, math.sin(a * math.pi / 3)) for a in range(6)],
                   [tuple(range(6))])
check(hexa.triangle_count == 4 and hexa.vertex_count == 6, "a hexagon: 6 verts, 4 tris")

tet = M.from_mesh(TETRA_V, TETRA_F, smooth=True)
check(tet.vertex_count == 12 and tet.triangle_count == 4,
      "tetra: every face gets its own corners (12 verts), 4 tris; smooth too")
check(tet.bounds == ((-1.0, -1.0, -1.0), (1.0, 1.0, 1.0)), "tetra bounds %s" % (tet.bounds,))

# Bounds cover the vertices the faces use, not unused ones.
unused = M.from_mesh([(0, 0, 0), (1, 0, 0), (0, 1, 0), (50, 50, 50)], [(0, 1, 2)])
check(unused.bounds == ((0.0, 0.0, 0.0), (1.0, 1.0, 0.0)), "an unused vertex is not in bounds")

# Per-face unlit: a second submesh.
half = M.from_mesh(TETRA_V, TETRA_F, unlit=[False, True, False, True])
check(half.mesh_count == 2 and half.triangle_count == 4, "mixed unlit: 2 submeshes, 4 tris")
check(M.from_mesh(TETRA_V, TETRA_F, unlit=[True] * 4).mesh_count == 1, "all unlit: 1 submesh")
check(M.from_mesh(TETRA_V, TETRA_F, unlit=True).mesh_count == 1, "unlit=True: every face")
check(M.from_mesh(TETRA_V, TETRA_F, unlit=False).mesh_count == 1, "unlit=False: none")

# Accepted colour forms.
M.from_mesh(TETRA_V, TETRA_F, face_colors=(255, 0, 0))
M.from_mesh(TETRA_V, TETRA_F, face_colors="red")
M.from_mesh(TETRA_V, TETRA_F, face_colors=mcrfpy.Color(1, 2, 3))
M.from_mesh(TETRA_V, TETRA_F, face_colors=[(255, 0, 0), "green", mcrfpy.Color(0, 0, 255), (9, 9, 9, 128)])
M.from_mesh(TETRA_V, TETRA_F, vertex_colors=[(255, 0, 0)] * 4)
# Any sequences/iterables of numbers; ints and floats.
M.from_mesh(((0.0, 0.0, 0.0), [1, 0, 0], (0, 1.5, 0)), iter([[0, 1, 2]]))
check(M.from_mesh([], []).vertex_count == 0, "no faces: an empty model")

# --- validation ----------------------------------------------------------------------------
fm = M.from_mesh
raises(TypeError, lambda: fm(5, [(0, 1, 2)]), "vertices")
raises(TypeError, lambda: fm([(0, 0, 0), 7, (0, 1, 0)], [(0, 1, 2)]), "vertices[1]")
raises(ValueError, lambda: fm([(0, 0, 0), (1, 0), (0, 1, 0)], [(0, 1, 2)]), "vertices[1]", "3")
raises(TypeError, lambda: fm([(0, 0, 0), (1, "x", 0), (0, 1, 0)], [(0, 1, 2)]), "vertices[1]")
raises(ValueError, lambda: fm([(0, 0, 0), (1, 0, 0), (0, float("nan"), 0)], [(0, 1, 2)]),
       "vertices[2]", "finite")
raises(ValueError, lambda: fm([(0, 0, 0), (1, 0, 0), (0, float("inf"), 0)], [(0, 1, 2)]),
       "vertices[2]", "finite")
V3 = [(0, 0, 0), (1, 0, 0), (0, 1, 0)]
raises(TypeError, lambda: fm(V3, 3), "faces")
raises(TypeError, lambda: fm(V3, [5]), "faces[0]")
raises(ValueError, lambda: fm(V3, [(0, 1, 2), (0, 1)]), "faces[1]", "3")
raises(IndexError, lambda: fm(V3, [(0, 1, 3)]), "faces[0][2]", "3")
raises(IndexError, lambda: fm(V3, [(0, 1, 2), (0, -1, 2)]), "faces[1][1]", "-1")
raises(TypeError, lambda: fm(V3, [(0, 1.0, 2)]), "faces[0][1]")
raises(ValueError, lambda: fm(V3, [(0, 1, 1)]), "faces[0]", "repeats")
raises(ValueError, lambda: fm([(0, 0, 0), (1, 0, 0), (2, 0, 0)], [(0, 1, 2)]),
       "faces[0]", "zero area")
raises(ValueError, lambda: fm([(0, 0, 0), (1, 0, 0), (2, 0, 0), (5, 5, 5)], [(3, 0, 1), (0, 1, 2)]),
       "faces[1]", "zero area")
# A concave polygon whose fan from its first corner folds over.
ARROW = [(0, 0, 0), (2, 1, 0), (0, 2, 0), (1, 1, 0)]  # corner 3 is reflex
raises(ValueError, lambda: fm(ARROW, [(1, 2, 3, 0)]), "faces[0]", "convex")
# Fanned from its reflex corner the fan would be right, but the face is still not convex.
raises(ValueError, lambda: fm(ARROW, [(3, 0, 1, 2)]), "faces[0]", "convex")
# A corner collinear with the first corner leaves an empty fan triangle.
MID = [(0, 0, 0), (1, 0, 0), (2, 0, 0), (2, 2, 0), (0, 2, 0)]
raises(ValueError, lambda: fm(MID, [(0, 1, 2, 3, 4)]), "faces[0]", "collinear")
# ...but the same corner elsewhere in the outline is fine (a straight corner, fan intact).
check(fm(MID, [(1, 2, 3, 4, 0)]).triangle_count == 3, "a straight corner not next to the fan's apex")
# A self-crossing (bow-tie) quad and a pentagram.
raises(ValueError, lambda: fm(QUAD_V, [(0, 2, 1, 3)]), "faces[0]")
STAR = [(math.cos(math.pi / 2 + k * 4 * math.pi / 5), math.sin(math.pi / 2 + k * 4 * math.pi / 5), 0)
        for k in range(5)]
raises(ValueError, lambda: fm(STAR, [(0, 1, 2, 3, 4)]), "faces[0]")
# Planarity: tolerance 1e-3 x the face's longest edge.
raises(ValueError, lambda: fm([(-1, -1, 0), (1, -1, 0), (1, 1, 0.01), (-1, 1, 0)], [(0, 1, 2, 3)]),
       "faces[0]", "planar")
check(fm([(-1, -1, 0), (1, -1, 0), (1, 1, 0.0005), (-1, 1, 0)], [(0, 1, 2, 3)]).triangle_count == 2,
      "a quad 0.0005 off its plane (edge 2) is planar enough")
raises(ValueError, lambda: fm(QUAD_V + [(0, 0, 5)], [(0, 1, 2), (0, 1, 2, 4)]), "faces[1]")

raises(ValueError, lambda: fm(TETRA_V, TETRA_F, face_colors=[(255, 0, 0)] * 3), "face_colors", "4")
raises(ValueError, lambda: fm(TETRA_V, TETRA_F, face_colors=[(255, 0, 0), 5, (0, 0, 0), (0, 0, 0)]),
       "face_colors[1]")
raises(ValueError, lambda: fm(TETRA_V, TETRA_F, face_colors=[(255, 0, 0), (0, 0, 0),
                                                              (0, 0, 300), (0, 0, 0)]),
       "face_colors[2]")
raises(ValueError, lambda: fm(TETRA_V, TETRA_F, vertex_colors=[(255, 0, 0)] * 3), "vertex_colors", "4")
raises(TypeError, lambda: fm(TETRA_V, TETRA_F, vertex_colors=[(1, 1, 1), None, (1, 1, 1), (1, 1, 1)]),
       "vertex_colors[1]")
raises(ValueError, lambda: fm(TETRA_V, TETRA_F, face_colors="red", vertex_colors=["red"] * 4),
       "face_colors", "vertex_colors")

QUV = [[(0, 1), (1, 1), (1, 0), (0, 0)]]
raises(ValueError, lambda: fm(QUAD_V, [(0, 1, 2, 3)], uvs=QUV * 2), "uvs", "1")
raises(ValueError, lambda: fm(QUAD_V, [(0, 1, 2, 3)], uvs=[[(0, 1), (1, 1), (1, 0)]]), "uvs[0]", "4")
raises(ValueError, lambda: fm(QUAD_V, [(0, 1, 2, 3)], uvs=[[(0, 1), (1, 1), (1,), (0, 0)]]), "uvs[0][2]")
raises(TypeError, lambda: fm(QUAD_V, [(0, 1, 2, 3)], uvs=[[(0, 1), (1, 1), "ab", (0, 0)]]), "uvs[0][2]")
raises(ValueError, lambda: fm(QUAD_V, [(0, 1, 2, 3)], uvs=[[(0, 1), (1, float("nan")), (1, 0), (0, 0)]]),
       "uvs[0][1]", "finite")
raises(ValueError, lambda: fm(QUAD_V, [(0, 1, 2, 3)], uvs=[[]]), "uvs[0]", "None")
# A None entry: that face is untextured. Textured / untextured faces are separate submeshes.
mixed = fm(TETRA_V, TETRA_F, uvs=[[(0, 0), (1, 0), (0, 1)], None, None, [(0, 0), (1, 0), (0, 1)]])
check(mixed.mesh_count == 2 and mixed.triangle_count == 4, "mixed uvs/None: 2 submeshes")
check(fm(TETRA_V, TETRA_F, uvs=[None, [(0, 0), (1, 0), (0, 1)], None, [(0, 0), (1, 0), (0, 1)]],
         unlit=[True, True, False, False]).mesh_count == 4, "unlit x textured: 4 submeshes")
raises(ValueError, lambda: fm(TETRA_V, TETRA_F, uvs=[None] * 4,
                              texture=mcrfpy.Texture.from_bytes(bytes(64), 4, 4, 4, 4)), "uvs")

raises(ValueError, lambda: fm(TETRA_V, TETRA_F, unlit=[True] * 3), "unlit", "4")
raises(TypeError, lambda: fm(TETRA_V, TETRA_F, unlit=[True, 1, False, False]), "unlit[1]")
raises(TypeError, lambda: fm(TETRA_V, TETRA_F, unlit="yes"), "unlit")

tex = mcrfpy.Texture.from_bytes(bytes([255, 255, 255, 255] * 16), 4, 4, 4, 4)
raises(ValueError, lambda: fm(QUAD_V, [(0, 1, 2, 3)], texture=tex), "uvs")
raises(TypeError, lambda: fm(QUAD_V, [(0, 1, 2, 3)], uvs=QUV, texture="tex.png"), "texture")
raises(TypeError, lambda: fm(QUAD_V, [(0, 1, 2, 3)], name=3), "name")

# --- Model3D.texture -----------------------------------------------------------------------
textured = fm(QUAD_V, [(0, 1, 2, 3)], uvs=QUV, texture=tex)
check(textured.texture is tex, "texture= is returned by .texture (same object)")
textured.texture = None
check(textured.texture is None, "texture can be cleared")
textured.texture = tex
check(textured.texture is tex, "and set again")
def set_tex(m, t):
    m.texture = t
raises(TypeError, lambda: set_tex(textured, 5), "Texture")
no_uv = fm(QUAD_V, [(0, 1, 2, 3)])
raises(ValueError, lambda: set_tex(no_uv, tex), "UV")
raises(ValueError, lambda: set_tex(fm(TETRA_V, TETRA_F, uvs=[None] * 4), tex), "UV")
raises(ValueError, lambda: set_tex(M(), tex), "UV")
no_uv.texture = None  # clearing is always allowed
for prim in (M.cube(), M.plane(), M.sphere(), M.cylinder(), M.cone()):
    prim.texture = tex
    check(prim.texture is tex, "%s has UVs: texture accepted" % prim.name)

# --- cylinder / cone (#622) ----------------------------------------------------------------
cyl = M.cylinder()
check(cyl.name == "cylinder", "cylinder name")
check(cyl.triangle_count == 4 * 12 - 4, "cylinder(12): 2 per side + 10 per cap = %d" % cyl.triangle_count)
(mn, mx) = cyl.bounds
check(all(abs(a - b) < 1e-5 for a, b in zip(mn + mx, (-0.5, -0.5, -0.5, 0.5, 0.5, 0.5))),
      "cylinder default bounds centred, r 0.5 h 1: %s" % (cyl.bounds,))
cyl8 = M.cylinder(radius=2.0, height=6.0, segments=8, color="red")
check(cyl8.triangle_count == 28 and cyl8.vertex_count == 8 * 4 + 16, "cylinder(8): 28 tris, 48 verts")
(mn, mx) = cyl8.bounds
check(abs(mn[1] + 3) < 1e-5 and abs(mx[1] - 3) < 1e-5 and abs(mx[0] - 2) < 1e-5,
      "cylinder(2, 6) spans y -3..3, x to 2: %s" % (cyl8.bounds,))
cone = M.cone(radius=1.0, height=2.0, segments=6)
check(cone.name == "cone" and cone.triangle_count == 6 + 4, "cone(6): 6 sides + 4 base tris")
(mn, mx) = cone.bounds
check(abs(mn[1] + 1) < 1e-5 and abs(mx[1] - 1) < 1e-5, "cone spans y -1..1: %s" % (cone.bounds,))
check(M.cone().triangle_count == 12 + 10, "cone default 12 segments")
for f in (M.cylinder, M.cone):
    raises(ValueError, lambda: f(segments=2), "segments")
    raises(ValueError, lambda: f(radius=0.0), "radius")
    raises(ValueError, lambda: f(radius=-1.0), "radius")
    raises(ValueError, lambda: f(height=float("nan")), "height")
    raises(ValueError, lambda: f(height=0.0), "height")
    raises(ValueError, lambda: f(color=5))
    raises(TypeError, lambda: f(color=[1, 2, 3]))

# --- Entity3D.unlit (#654) -----------------------------------------------------------------
e = mcrfpy.Entity3D()
check(e.unlit is False, "Entity3D.unlit defaults to False")
e.unlit = True
check(e.unlit is True, "Entity3D.unlit can be set")
check(mcrfpy.Entity3D(unlit=True).unlit is True, "Entity3D(unlit=True)")
e.unlit = 0
check(e.unlit is False, "Entity3D.unlit takes a truth value, as visible does")

if failures:
    print("FAIL: %d checks" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
