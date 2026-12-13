"""#652 / #654 pixels: a textured or unlit model leaves no shader state behind, and inherits none.

Model3D.render sets u_has_texture / the texture binding / u_unlit for each submesh it draws and
puts back the pass defaults (untextured, lit) afterwards. Every pair is drawn alone and then
together in both orders; each one's pixels must be exactly what it draws alone. Draw paths:
mesh instances of one layer (insertion order), entities (collection order), a terrain layer
after a layer of instances (z_index order), and a Model3D.cube entity (scale 3.0).
(A model-less entity draws nothing since #655, so it cannot stand in for the cube.)

Needs 3D capture in automation.screenshot() (#585 / #606).
"""
import os
import sys

import mcrfpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _vp3d_pixels import make_viewport, shot, px, check  # noqa: E402

M = mcrfpy.Model3D
# Lit from behind: a lit face toward the camera is ambient only, an unlit one is bright.
LIGHT = dict(light_dir=(0.2, -0.3, 1.0), light_color=(255, 255, 255), ambient_color=(40, 40, 40))
tex = mcrfpy.Texture.from_bytes(bytes([255, 0, 0, 255, 0, 255, 0, 255,
                                       0, 0, 255, 255, 255, 255, 0, 255]), 2, 2, 2, 2)
QV = [(-1.5, -1.5, 0), (1.5, -1.5, 0), (1.5, 1.5, 0), (-1.5, 1.5, 0)]
QF = [(0, 1, 2, 3)]
UV = [[(0, 1), (1, 1), (1, 0), (0, 0)]]
MODELS = {
    "textured": M.from_mesh(QV, QF, uvs=UV, texture=tex),
    "textured-unlit": M.from_mesh(QV, QF, uvs=UV, texture=tex, unlit=True),
    "plain": M.from_mesh(QV, QF),               # texcoords all (0, 0): a leak would show red
    "plain-uv": M.from_mesh(QV, QF, uvs=UV),    # has UVs, no texture
    "unlit": M.from_mesh(QV, QF, unlit=[True]),
    "cube-textured": None,                      # filled below
}
cube = M.cube(3.0)
cube.texture = tex
MODELS["cube-textured"] = cube
CUBE = M.cube(1.0)
POS = {"L": (-2.5, 0.0, 0.0), "R": (2.5, 0.0, 0.0)}
SAMPLES = {"L": [(46, 52), (62, 52), (46, 68), (62, 68)], "R": [(98, 52), (114, 52), (98, 68), (114, 68)]}
n = [0]


def scene(items, path):
    """items: [(model_name or None for a plain Model3D.cube(1.0) at scale 3.0, side, entity_unlit)] in draw order."""
    n[0] += 1
    vp = make_viewport("lk%d" % n[0], (0, 0, 10), (0, 0, 0), **LIGHT)
    vp.add_layer("empty")
    for name, side, eunlit in items:
        if path == "mesh":
            vp.add_mesh("m", MODELS[name], POS[side])
        else:
            e = mcrfpy.Entity3D(pos=(0, 0), unlit=eunlit, scale=3.0 if name is None else 1.0)
            vp.entities.append(e)
            e.model = CUBE if name is None else MODELS[name]
            e.world_x, e.world_y, e.world_z = POS[side]
    img = shot()
    return {side: [px(img, *p) for p in SAMPLES[side]] for side in ("L", "R")}


PAIRS = [("textured", "plain"), ("textured", "plain-uv"), ("unlit", "plain"),
         ("textured-unlit", "plain"), ("textured-unlit", "unlit"), ("cube-textured", "plain"),
         ("unlit", "textured")]
for path in ("mesh", "entity"):
    for a, b in PAIRS:
        alone_a = scene([(a, "L", False)], path)["L"]
        alone_b = scene([(b, "R", False)], path)["R"]
        for order in ((a, "L"), (b, "R")), ((b, "R"), (a, "L")):
            got = scene([(nm, side, False) for nm, side in order], path)
            label = "%s: %s" % (path, " then ".join(nm for nm, _ in order))
            check(got["L"] == alone_a and got["R"] == alone_b,
                  "%s: each draws as it does alone (L %s vs %s, R %s vs %s)"
                  % (label, got["L"], alone_a, got["R"], alone_b))

# Sanity: the cases differ where they should (a leak test that cannot fail proves nothing).
t, p, u = (scene([(nm, "L", False)], "mesh")["L"] for nm in ("textured", "plain", "unlit"))
check(t[0][0] != t[1][0] or t[0][1] != t[1][1], "textured quad shows different texels: %s" % t)
check(max(p[0]) < 90 and min(u[0]) > 240, "plain is dark (%s), unlit bright (%s)" % (p[0], u[0]))

# The None cases must draw something (a model-less entity draws nothing: black == black).
for unlit in (True, False):
    drawn = scene([(None, "L", unlit)], "entity")["L"]
    check(any(max(c[:3]) > 0 for c in drawn), "cube entity (unlit=%s) draws non-black pixels: %s" % (unlit, drawn))

# Entity3D.unlit next to a lit entity, both orders; and a cube entity.
for a, b in (((("plain", "L", True)), ("plain", "R", False)), ((None, "L", True), (None, "R", False)),
             ((None, "L", False), ("textured", "R", False))):
    alone_a = scene([a], "entity")["L"]
    alone_b = scene([b], "entity")["R"]
    for order in ((a, b), (b, a)):
        got = scene(list(order), "entity")
        check(got["L"] == alone_a and got["R"] == alone_b,
              "entities %s: as alone (L %s vs %s, R %s vs %s)"
              % ([(x[0], x[2]) for x in order], got["L"], alone_a, got["R"], alone_b))

# A terrain layer drawn after a layer holding a textured, unlit model (z_index order).
def terrain(with_model):
    n[0] += 1
    vp = make_viewport("lt%d" % n[0], (4, 6, 12), (4, 0, 4), **LIGHT)
    vp.add_layer("props", z_index=0)
    vp.add_layer("ground", z_index=1)
    if with_model:
        vp.add_mesh("props", MODELS["textured-unlit"], (-3.0, 2.0, 4.0))
    hm = mcrfpy.HeightMap((8, 8))
    vp.build_terrain("ground", hm, y_scale=1.0, cell_size=1.0)
    img = shot()
    return [px(img, x, y) for x, y in ((80, 80), (100, 90), (60, 95))]

alone, after = terrain(False), terrain(True)
check(max(alone[0]) > 0 and after == alone, "terrain after a textured unlit model: %s vs %s" % (after, alone))

print("PASS")
sys.exit(0)
