"""#621 / #622 / #652 / #654 pixels: what a Model3D built with from_mesh (and the cylinder and
cone primitives) draws.

Camera at (0, 0, 10) looking at the origin: screen right is +x, screen up is +y, and a face in
the z = 0 plane faces the camera when its corners run counter-clockwise as seen from +z.
At that distance one world unit is about 10.4 pixels.

Needs 3D capture in automation.screenshot() (#585 / #606).
"""
import os
import sys

import mcrfpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _vp3d_pixels import make_viewport, shot, px, mask_bbox, check, W, H  # noqa: E402

M = mcrfpy.Model3D
CAM, TGT = (0, 0, 10), (0, 0, 0)
FLAT = dict(light_color=(0, 0, 0), ambient_color=(255, 255, 255))
n = [0]


def view(**kw):
    n[0] += 1
    return make_viewport("fm%d" % n[0], kw.pop("cam", CAM), kw.pop("tgt", TGT), **kw)


def near(a, b, tol=10):
    return all(abs(x - y) <= tol for x, y in zip(a, b))


RED, GREEN, BLUE, WHITE, YELLOW = (255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 255), (255, 255, 0)
QUAD_V = [(-2, -2, 0), (2, -2, 0), (2, 2, 0), (-2, 2, 0)]   # corners BL, BR, TR, TL

# 1. Per-face colours: the quad as two triangles, lower-right red, upper-left green.
vp = view(**FLAT)
vp.add_mesh("m", M.from_mesh(QUAD_V, [(0, 1, 2), (0, 2, 3)], face_colors=[RED, GREEN]), (0, 0, 0))
img = shot()
check(near(px(img, 92, 72), RED), "lower-right triangle is red: %s" % (px(img, 92, 72),))
check(near(px(img, 68, 48), GREEN), "upper-left triangle is green: %s" % (px(img, 68, 48),))
check(px(img, 80, 20) == (0, 0, 0) and px(img, 140, 60) == (0, 0, 0), "nothing outside the quad")

# 1b. One colour for every face.
vp = view(**FLAT)
vp.add_mesh("m", M.from_mesh(QUAD_V, [(0, 1, 2, 3)], face_colors=(0, 0, 255)), (0, 0, 0))
img = shot()
check(near(px(img, 70, 70), BLUE) and near(px(img, 90, 50), BLUE), "face_colors=one colour: all blue")

# 1c. Vertex colours interpolate: a red corner and a blue corner.
vp = view(**FLAT)
vp.add_mesh("m", M.from_mesh(QUAD_V, [(0, 1, 2, 3)], vertex_colors=[RED, RED, BLUE, BLUE]), (0, 0, 0))
img = shot()
lo, hi = px(img, 80, 78), px(img, 80, 42)
check(lo[0] > 180 and lo[2] < 70 and hi[2] > 180 and hi[0] < 70,
      "vertex colours: red at the bottom %s, blue at the top %s" % (lo, hi))

# 2. Winding and culling: counter-clockwise seen from the viewer is the front; back faces are
#    culled. The same quad wound clockwise draws nothing; seen from behind, nothing.
vp = view(**FLAT)
vp.add_mesh("m", M.from_mesh(QUAD_V, [(0, 3, 2, 1)]), (0, 0, 0))
bb, _ = mask_bbox(shot(), 1)
check(bb is None, "clockwise from the camera: culled, nothing drawn (%s)" % (bb,))
vp = view(cam=(0, 0, -10), **FLAT)
vp.add_mesh("m", M.from_mesh(QUAD_V, [(0, 1, 2, 3)]), (0, 0, 0))
bb, _ = mask_bbox(shot(), 1)
check(bb is None, "counter-clockwise quad seen from behind: culled (%s)" % (bb,))
vp = view(cam=(0, 0, -10), **FLAT)
vp.add_mesh("m", M.from_mesh(QUAD_V, [(0, 3, 2, 1)]), (0, 0, 0))
bb, pts = mask_bbox(shot(), 1)
check(bb is not None and len(pts) > 1000, "clockwise quad seen from behind: drawn (%d px)" % len(pts))

# 2b. A tetrahedron with outward (counter-clockwise from outside) faces seen from (4, 3, 6):
#     faces 0 and 1 face the camera, 2 and the base face away.
TETRA_V = [(0, 1, 0), (-1, -1, 1), (1, -1, 1), (0, -1, -1)]
TETRA_F = [(0, 1, 2), (0, 2, 3), (0, 3, 1), (1, 3, 2)]
vp = view(cam=(4, 3, 6), **FLAT)
vp.add_mesh("m", M.from_mesh(TETRA_V, TETRA_F, face_colors=[RED, GREEN, BLUE, YELLOW]), (0, 0, 0),
            scale=2.0)
img = shot()
seen = set()
for y in range(H):
    for x in range(W):
        c = px(img, x, y)
        for name, ref in (("red", RED), ("green", GREEN), ("blue", BLUE), ("yellow", YELLOW)):
            if near(c, ref, 6):
                seen.add(name)
check(seen == {"red", "green"}, "tetra: the two front faces' colours and no other: %s" % sorted(seen))

# 3. Flat vs smooth: an octahedron lit from the camera's side. Flat: one shade per face.
#    Smooth: the +x+y+z face is bright next to its +z corner (normal = +z) and dark toward
#    its +x corner (normal = +x, perpendicular to the light).
OCT_V = [(1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0, 1), (0, 0, -1)]
OCT_F = [(4, 0, 2), (4, 2, 1), (4, 1, 3), (4, 3, 0), (5, 2, 0), (5, 1, 2), (5, 3, 1), (5, 0, 3)]
LIGHT = dict(light_dir=(0, 0, -1), light_color=(255, 255, 255), ambient_color=(0, 0, 0))
P_IN, P_OUT = (83, 57), (110, 55)   # both inside the +x+y+z face on screen
shade = {}
for smooth in (False, True):
    vp = view(**LIGHT)
    vp.add_mesh("m", M.from_mesh(OCT_V, OCT_F, smooth=smooth), (0, 0, 0), scale=4.0)
    img = shot()
    shade[smooth] = (px(img, *P_IN), px(img, *P_OUT))
(fa, fb), (sa, sb) = shade[False], shade[True]
check(max(fa) > 60 and near(fa, fb, 3), "flat: one shade across the face %s %s" % (fa, fb))
check(sa[0] > sb[0] + 60, "smooth: bright by the +z corner %s, darker toward +x %s" % (sa, sb))
check(sa[0] > fa[0] + 30, "smooth near +z is brighter than the flat face: %s vs %s" % (sa, fa))

# 4. Texture: 2x2 texels, red top-left, green top-right, blue bottom-left, white bottom-right.
#    UV (0, 0) is the image's top-left; corners BL, BR, TR, TL get (0,1) (1,1) (1,0) (0,0).
tex = mcrfpy.Texture.from_bytes(bytes([255, 0, 0, 255, 0, 255, 0, 255,
                                       0, 0, 255, 255, 255, 255, 255, 255]), 2, 2, 2, 2)
QUAD_UV = [[(0, 1), (1, 1), (1, 0), (0, 0)]]
TL, TR, BL, BR = (68, 48), (92, 48), (68, 72), (92, 72)
for affine in (False, True):
    vp = view(**FLAT)
    vp.enable_affine = affine
    vp.add_mesh("m", M.from_mesh(QUAD_V, [(0, 1, 2, 3)], uvs=QUAD_UV, texture=tex), (0, 0, 0))
    img = shot()
    got = [px(img, *p) for p in (TL, TR, BL, BR)]
    check(all(near(g, e) for g, e in zip(got, (RED, GREEN, BLUE, WHITE))),
          "textured quad (affine=%s): TL red, TR green, BL blue, BR white: %s" % (affine, got))

# 4b. Texel x vertex colour x per-draw tint.
vp = view(**FLAT)
m = M.from_mesh(QUAD_V, [(0, 1, 2, 3)], uvs=QUAD_UV, face_colors=(255, 255, 0))
m.texture = tex                                   # assigned after construction
vp.add_mesh("m", m, (0, 0, 0), color=(255, 255, 255))
img = shot()
check(near(px(img, *BR), YELLOW) and near(px(img, *TR), GREEN) and near(px(img, *BL), (0, 0, 0)),
      "white texel x yellow face = yellow, green x yellow = green, blue x yellow = black: %s %s %s"
      % (px(img, *BR), px(img, *TR), px(img, *BL)))
vp = view(**FLAT)
vp.add_mesh("m", m, (0, 0, 0), color=(0, 255, 255))
check(near(px(shot(), *BR), GREEN), "x tint (0,255,255): yellow face, white texel -> green")
m.texture = None
vp = view(**FLAT)
vp.add_mesh("m", m, (0, 0, 0))
img = shot()
check(near(px(img, *TL), YELLOW) and near(px(img, *BR), YELLOW), "texture cleared: plain yellow")

# 4d. uvs entry None: that face is untextured, the other samples the texture (same model).
vp = view(**FLAT)
vp.add_mesh("m", M.from_mesh(QUAD_V, [(0, 1, 2), (0, 2, 3)], face_colors=[(255, 255, 0), (255, 255, 0)],
                              uvs=[[(0, 1), (1, 1), (1, 0)], None], texture=tex), (0, 0, 0))
img = shot()
# lower-right triangle textured: BR texel white x yellow = yellow, near TR texel green x yellow
check(near(px(img, *BR), YELLOW) and near(px(img, 94, 56), GREEN),
      "textured face of a mixed model: %s %s" % (px(img, *BR), px(img, 94, 56)))
# upper-left triangle untextured: plain yellow (a texture leak would show red at TL)
check(near(px(img, *TL), YELLOW) and near(px(img, 66, 66), YELLOW),
      "None-uvs face of the same model is its colour only: %s %s" % (px(img, *TL), px(img, 66, 66)))

# 4c. A primitive takes a texture the same way: the cube's front face, top of the image up.
vp = view(**FLAT)
cube = M.cube(4.0)
cube.texture = tex
vp.add_mesh("m", cube, (0, 0, 0))
img = shot()
got = [px(img, *p) for p in ((70, 50), (90, 50), (70, 70), (90, 70))]
check(all(near(g, e) for g, e in zip(got, (RED, GREEN, BLUE, WHITE))),
      "textured cube front face is upright: %s" % (got,))

# 5. Unlit faces (#654): lit from behind, the lit face is ambient only, the unlit one is at
#    full brightness (clamp(ambient + light)), like a billboard.
BEHIND = dict(light_dir=(0, 0, 1), light_color=(255, 255, 255), ambient_color=(40, 40, 40))
TWO_V = [(-4, -1, 0), (-1, -1, 0), (-1, 1, 0), (-4, 1, 0), (1, -1, 0), (4, -1, 0), (4, 1, 0), (1, 1, 0)]
TWO_F = [(0, 1, 2, 3), (4, 5, 6, 7)]
LEFT, RIGHT = (54, 60), (106, 60)
vp = view(**BEHIND)
vp.add_mesh("m", M.from_mesh(TWO_V, TWO_F, unlit=[False, True]), (0, 0, 0))
img = shot()
l, r = px(img, *LEFT), px(img, *RIGHT)
check(max(l) < 60 and min(r) > 240, "lit face dark (%s), unlit face full brightness (%s)" % (l, r))
vp = view(**dict(BEHIND, light_dir=(0, 0, -1)))
vp.add_mesh("m", M.from_mesh(TWO_V, TWO_F, unlit=[False, True]), (0, 0, 0))
img = shot()
l, r = px(img, *LEFT), px(img, *RIGHT)
check(min(l) > 240 and min(r) > 240, "lit from the front both are bright: %s %s" % (l, r))

# 5b. Entity3D.unlit: the whole entity (#655: a model-less entity draws nothing, so the
# second case is Model3D.cube()).
def entity_shot(unlit, model):
    vp = view(**BEHIND)
    vp.add_layer("empty")
    e = mcrfpy.Entity3D(pos=(0, 0), unlit=unlit)
    vp.entities.append(e)
    if model is not None:
        e.model = model
    e.world_x, e.world_y, e.world_z = (0.0, 0.0, 0.0)
    return px(shot(), 80, 60)

quad = M.from_mesh(QUAD_V, [(0, 1, 2, 3)])
off, on = entity_shot(False, quad), entity_shot(True, quad)
check(max(off) < 60 and min(on) > 240, "Entity3D.unlit with a model: %s -> %s" % (off, on))
off, on = entity_shot(False, M.cube(1.0)), entity_shot(True, M.cube(1.0))
check(max(off) < 60 and min(on) > 240, "Entity3D.unlit, Model3D.cube(): %s -> %s" % (off, on))

# 6. Cylinder and cone silhouettes (axis +y, centred on the origin).
vp = view(**FLAT)
vp.add_mesh("m", M.cylinder(radius=1.0, height=6.0, segments=16), (0, 0, 0))
bb, _ = mask_bbox(shot(), 1)
w, h = bb[2] - bb[0] + 1, bb[3] - bb[1] + 1
check(abs((bb[0] + bb[2]) / 2 - 80) <= 1 and abs((bb[1] + bb[3]) / 2 - 60) <= 2,
      "cylinder centred on its origin: %s" % (bb,))
# 103.9 / d pixels per unit at depth d: the sides at x = +-1 are at d = 10 (20.8 px wide); the
# rims at y = +-3 nearest the camera are at d = 9 (69.3 px tall).
check(19 <= w <= 23 and 67 <= h <= 72, "cylinder r 1, height 6: %dx%d, expected ~21x69" % (w, h))

vp = view(**FLAT)
vp.add_mesh("m", M.cone(radius=2.0, height=4.0, segments=16), (0, 0, 0))
img = shot()
bb, _ = mask_bbox(img, 1)
row = lambda y: [x for x in range(W) if max(px(img, x, y)) > 1]  # noqa: E731
top, bottom = row(bb[1] + 3), row(bb[3] - 3)
check(len(top) < len(bottom) / 4, "cone: narrow at the top (%d px), wide at the base (%d px)"
      % (len(top), len(bottom)))
check(abs((bb[1] + bb[3]) / 2 - 60) <= 3, "cone centred on its origin vertically: %s" % (bb,))

print("PASS")
sys.exit(0)
