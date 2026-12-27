"""#811: Entity3D.set_material_cell() flips one material's atlas cell, leaving the rest alone.

A model built with from_mesh(materials=, face_materials=) has two materials side by side: "body"
(x -2..0, a 32 x 32 texture of four colour quadrants and ONE 32 x 32 sprite cell) and "face"
(x 0..2, a 2 x 2 atlas of 16 x 16 cells: red, green / blue, white). An entity's face material
shows one cell while the body draws its whole texture; two entities sharing the model show
their own cells. The whole-model sprite_index (#742) applies to the materials without a cell
of their own, counted in each material's texture. Also: the "material[NAME].sprite_index"
animation (a frame list, hold= stepping), None restoring, every error, glTF models (names,
indices, the Model3D.texture override's cells), and a stale cell at draw time (child process).

Camera at (0, 0, 10) looking at the origin, flat white light: one world unit is about 10.39
pixels, screen x = 80 + 10.39 * world x, y = 60 - 10.39 * world y.
"""
import os
import subprocess
import sys
import tempfile

import mcrfpy

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "fixtures"))
from _vp3d_pixels import make_viewport, shot, px, check  # noqa: E402
import build_textured_models as fx  # noqa: E402

M = mcrfpy.Model3D
FLAT = dict(light_color=(0, 0, 0), ambient_color=(255, 255, 255))
SCALE = 10.39
RED, GREEN, BLUE, WHITE = (255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 255)
CYAN, MAGENTA, YELLOW, GREY = (0, 255, 255), (255, 0, 255), (255, 255, 0), (128, 128, 128)
CELLS = (RED, GREEN, BLUE, WHITE)          # face atlas: cell 0 TL, 1 TR, 2 BL, 3 BR (left halves)
ALTS = ((255, 128, 0), (128, 0, 255), (0, 128, 0), (0, 128, 128))   # the cells' right halves
QUADS = (CYAN, MAGENTA, YELLOW, GREY)      # body texture quadrants (one cell)


def near(a, b, tol=10):
    return all(abs(x - y) <= tol for x, y in zip(a, b))


def texture(colours, cell, alts=None):
    """32 x 32 texture: four 16 x 16 quadrants in `colours` order; sprite cells cell x cell.
    With `alts`, each quadrant's right half is alts[i] instead: a cell with internal structure,
    so a cell clamped onto the quad instead of mapped (one colour smeared) is caught."""
    data = []
    for y in range(32):
        for x in range(32):
            q = (y // 16) * 2 + (x // 16)
            data.extend((alts if alts and x % 16 >= 8 else colours)[q] + (255,))
    return mcrfpy.Texture.from_bytes(bytes(data), 32, 32, cell, cell)


BODY_TEX = texture(QUADS, 32)        # 1 cell
FACE_TEX = texture(CELLS, 16, ALTS)  # 4 cells, each left | right
BODY_ATLAS = texture(QUADS, 16)      # 4 cells (the precedence test's body)
check(BODY_TEX.sprite_count == 1 and FACE_TEX.sprite_count == 4, "fixture textures")

VERTS = [(-2, -1, 0), (0, -1, 0), (0, 1, 0), (-2, 1, 0), (0, -1, 0), (2, -1, 0), (2, 1, 0), (0, 1, 0)]
FACES = [(0, 1, 2, 3), (4, 5, 6, 7)]
UV = [(0, 1), (1, 1), (1, 0), (0, 0)]   # image top-left at the quad's top-left


def model(body_tex=BODY_TEX, face_tex=FACE_TEX, skinned=False, **extra):
    kw = dict(uvs=[UV, UV], materials=[("body", body_tex), ("face", face_tex)],
              face_materials=[0, 1], name="hero")
    if skinned:
        kw.update(bones=[("root", -1)], joints=[(0,)] * 8, weights=[(1.0,)] * 8)
    kw.update(extra)
    return M.from_mesh(VERTS, FACES, **kw)


n = [0]


def view():
    n[0] += 1
    return make_viewport("mc%d" % n[0], (0, 0, 10), (0, 0, 0), **FLAT)


def entity(vp, m, x, **kw):
    e = mcrfpy.Entity3D(model=m, **kw)
    vp.entities.append(e)
    e.world_x, e.world_y, e.world_z = x, 0.0, 0.0
    return e


def sx(wx):
    return int(round(80 + wx * SCALE))


def region(img, x0, x1):
    """Every pixel of the screen columns covering world x0..x1 (inset 2 px), rows y -0.8..0.8."""
    return [px(img, x, y) for y in range(int(60 - 0.8 * SCALE), int(60 + 0.8 * SCALE))
            for x in range(sx(x0) + 2, sx(x1) - 2)]


def quadrants(img, cx_world):
    """The four quadrant colours of a 2 x 2 quad centred on world x cx_world."""
    c = sx(cx_world)
    return [px(img, c + dx, 60 + dy) for dx, dy in ((-7, -7), (7, -7), (-7, 7), (7, 7))]


def solid(img, cx_world, want):
    got = quadrants(img, cx_world) + [px(img, sx(cx_world), 60)]
    return all(near(g, want) for g in got), got


def cell(img, cx_world, i):
    """Face cell i mapped over the whole quad: its left half on the quad's left, right on the
    right, at several heights."""
    c = sx(cx_world)
    got_l = [px(img, c + dx, 60 + dy) for dx in (-8, -3) for dy in (-7, 0, 7)]
    got_r = [px(img, c + dx, 60 + dy) for dx in (3, 8) for dy in (-7, 0, 7)]
    ok = all(near(g, CELLS[i]) for g in got_l) and all(near(g, ALTS[i]) for g in got_r)
    return ok, (got_l, got_r)


# The whole face atlas at (+-7, +-7): u 0.16 is cell 0's / 2's left half, 0.84 cell 1's / 3's right
FACE_WHOLE = (RED, ALTS[1], BLUE, ALTS[3])


def whole(img, cx_world, colours):
    got = quadrants(img, cx_world)
    return all(near(g, w) for g, w in zip(got, colours)), got


# Entity at x = -3: body centred on world -4, face on -2. At x = +3: body 2, face 4.
# --- 1. the face shows its cell, the body is untouched (static, skinned, posed) -----------
for mode in ("static", "skinned", "posed"):
    vp = view()
    m = model(skinned=mode != "static")
    check(m.material_names == ("body", "face"), "from_mesh materials are listed: %r" % (m.material_names,))
    e = entity(vp, m, -3.0)
    if mode == "posed":
        e.set_bone_pose("root", rotation=(0.0, 0.0, 0.0, 1.0))
    img = shot()
    base_body = region(img, -5, -3)
    ok, got = whole(img, -2, FACE_WHOLE)
    check(ok, "%s: no cell: the face draws its whole atlas: %s" % (mode, got))
    ok, got = whole(img, -4, QUADS)
    check(ok, "%s: the body draws its whole texture: %s" % (mode, got))
    for c_ in (3, 0, 2, 1):
        e.set_material_cell("face", c_)
        check(e.material_cell("face") == c_, "material_cell reads back %d" % c_)
        img = shot()
        ok, got = cell(img, -2, c_)
        check(ok, "%s: face cell %d mapped (%s | %s): %s" % (mode, c_, CELLS[c_], ALTS[c_], got))
        check(region(img, -5, -3) == base_body, "%s: body pixels identical under face cell %d" % (mode, c_))

    # Two entities, one model, different face cells: each its own.
    vp = view()
    a = entity(vp, m, -3.0)
    b = entity(vp, m, 3.0)
    if mode == "posed":
        for ent in (a, b):
            ent.set_bone_pose("root", rotation=(0.0, 0.0, 0.0, 1.0))
    a.set_material_cell("face", 1)
    b.set_material_cell(1, 2)          # by index
    img = shot()
    check(cell(img, -2, 1)[0], "%s: entity A's face is cell 1 (green): %s" % (mode, cell(img, -2, 1)[1]))
    check(cell(img, 4, 2)[0], "%s: entity B's face is cell 2 (blue): %s" % (mode, cell(img, 4, 2)[1]))
    check(whole(img, -4, QUADS)[0] and whole(img, 2, QUADS)[0], "%s: both bodies whole" % mode)
    check(b.material_cell("face") == 2 and b.material_cells == {"face": 2},
          "%s: a cell set by index reads back by name: %r" % (mode, b.material_cells))

# --- 2. None restores; a cell does not leak into the next entity's draw -------------------
vp = view()
m = model()
a = entity(vp, m, -3.0)
b = entity(vp, m, 3.0)
a.set_material_cell("face", 3)
img = shot()
check(cell(img, -2, 3)[0], "A's face white (cell 3)")
check(whole(img, 4, FACE_WHOLE)[0], "B, drawn after A, shows its whole face atlas: %s" % (whole(img, 4, FACE_WHOLE)[1],))
a.set_material_cell("face", None)
check(a.material_cell("face") is None and a.material_cells == {}, "None clears the cell")
check(whole(shot(), -2, FACE_WHOLE)[0], "None again: A's whole face atlas")

# --- 3. precedence over the whole-model sprite_index --------------------------------------
vp = view()
m = model(body_tex=BODY_ATLAS)
e = entity(vp, m, -3.0, sprite_index=2)
img = shot()
check(solid(img, -4, YELLOW)[0] and cell(img, -2, 2)[0],
      "sprite_index 2 applies to both materials, each in its own texture: body %s face %s"
      % (solid(img, -4, YELLOW)[1], cell(img, -2, 2)[1]))
e.set_material_cell("face", 1)
img = shot()
check(cell(img, -2, 1)[0], "the face's own cell wins: %s" % (cell(img, -2, 1)[1],))
check(solid(img, -4, YELLOW)[0], "the body keeps sprite_index's cell: %s" % (solid(img, -4, YELLOW)[1],))
e.set_material_cell("face", None)
check(cell(shot(), -2, 2)[0], "clearing the face's cell goes back to sprite_index's")
e.sprite_index = None
img = shot()
check(whole(img, -2, FACE_WHOLE)[0] and whole(img, -4, QUADS)[0], "both None: whole textures")

# --- 4. the whole-model sprite_index on material textures (#742 + #805) --------------------
m = model()                          # body: 1 cell, face: 4 cells
e = mcrfpy.Entity3D(model=m)
e.sprite_index = 0                   # every textured material has cell 0
try:
    e.sprite_index = 1
    check(False, "sprite_index 1 with a one-cell body: IndexError expected")
except IndexError as err:
    check("body" in str(err) and "1 cells" in str(err), "names the material that lacks it: %s" % err)
check(e.sprite_index == 0, "the refused value left sprite_index alone")


# --- 5. animation: a frame list, hold= stepping, an int animation -------------------------
def raises(exc, fn):
    try:
        fn()
    except exc as err:
        return str(err) or exc.__name__
    except Exception as err:  # noqa: BLE001
        print("    (raised %s: %s)" % (type(err).__name__, err))
        return None
    return None


vp = view()
m = model(skinned=True)
e = entity(vp, m, -3.0)
check(raises(ValueError, lambda: e.animate("material[face].sprite_index", 3, 1.0)) is not None,
      "animate to an int from None: ValueError (no start cell)")
e.animate("material[face].sprite_index", [0, 1, 2, 3], 3.0)
seen = []
for dt in (0.5, 1.0, 1.0, 1.0):
    mcrfpy.step(dt)
    seen.append(e.material_cell("face"))
    img = shot()
    check(cell(img, -2, seen[-1])[0], "animated face frame %r draws its cell" % seen[-1])
    check(whole(img, -4, QUADS)[0], "and the body stays whole")
check(seen == [0, 1, 2, 3], "the face flipbook stepped through every cell: %s" % seen)

# hold=: a frame list of 8 frames over 1.6 s would flip every 0.2 s; held at 0.4 s it shows a
# frame only at whole multiples of 0.4 s on the animation clock (every 4th 0.1 s step) and
# keeps it in between; the last frame lands at the end.
vp = view()
e = entity(vp, model(), -3.0)
e.set_material_cell("face", 0)
anim = e.animate("material[1].sprite_index", [0, 1, 2, 3, 0, 1, 2, 3], 1.6, hold=0.4)
check(anim.property == "material[1].sprite_index", "the animation runs under the index spelling: %r" % anim.property)
vals = []
for _ in range(16):
    mcrfpy.step(0.1)
    vals.append(e.material_cell("face"))
    check(cell(shot(), -2, vals[-1])[0], "held frame %r draws its cell" % vals[-1])
changes = [i for i in range(1, len(vals)) if vals[i] != vals[i - 1]]
inner = changes[:-1] if changes and changes[-1] == 15 else changes
gaps = [b_ - a_ for a_, b_ in zip(inner, inner[1:])]
check(vals[-1] == 3, "held animation ends on its last frame: %s" % vals)
check(len(inner) >= 2 and all(g_ == 4 for g_ in gaps),
      "held animation changes only every 0.4 s (4 steps): %s, changes at steps %s" % (vals, changes))

# animate()'s ends are checked against that material's texture
e2 = mcrfpy.Entity3D(model=model())
e2.set_material_cell("face", 0)
check(raises(IndexError, lambda: e2.animate("material[face].sprite_index", 4, 1.0)) is not None,
      "animate the face to cell 4 (4 cells): IndexError")
check(raises(IndexError, lambda: e2.animate("material[face].sprite_index", [0, 9], 1.0)) is not None,
      "a frame list with an out-of-range frame: IndexError")
check(raises(IndexError, lambda: e2.animate("material[body].sprite_index", [0, 1], 1.0)) is not None,
      "the body (1 cell) refuses frame 1: IndexError")
check(raises(KeyError, lambda: e2.animate("material[nose].sprite_index", 1, 1.0)) is not None,
      "unknown material in the property: KeyError")
check(raises(IndexError, lambda: e2.animate("material[7].sprite_index", 1, 1.0)) is not None,
      "material index out of range in the property: IndexError")
check(raises(ValueError, lambda: mcrfpy.Entity3D().animate("material[face].sprite_index", 1, 1.0)) is not None,
      "a material property on a model-less entity: ValueError")

# Int ends are checked again when the animation starts, and a shrunk texture is not clamped away.
e = mcrfpy.Entity3D(model=model())
e.set_material_cell("face", 0)
e.animate("material[face].sprite_index", 1, 0.5)
e.animate("material[face].sprite_index", 3, 0.5, delta=True, conflict_mode="queue")   # 0 + 3
err = None
try:
    for _ in range(4):
        mcrfpy.step(0.25)
except IndexError as exc:
    err = exc
check(err is not None and e.material_cell("face") == 1,
      "a queued delta whose end became 4 raises when it starts, writing nothing: %r" % e.material_cell("face"))
e.set_material_cell("face", 0)
chain = mcrfpy.AnimationChain((e, "material[face].sprite_index", 3, 0.5))
e.set_material_cell("face", None)
check(raises(ValueError, lambda: chain.start()) is not None, "a chain step starting from None: ValueError")
mm = model()
e = mcrfpy.Entity3D(model=mm)
e.set_material_cell("face", 0)
e.animate("material[face].sprite_index", 3, 1.0)
mcrfpy.step(0.5)
mm.texture = BODY_TEX                # one cell: the face's cell 3 no longer exists
for _ in range(3):
    mcrfpy.step(0.25)
check(e.material_cell("face") == 3, "not clamped to the shrunk texture: %r" % e.material_cell("face"))

# --- 6. errors -----------------------------------------------------------------------------
m = model()
e = mcrfpy.Entity3D(model=m)
check(raises(KeyError, lambda: e.set_material_cell("nose", 0)) is not None, "unknown name: KeyError")
check(raises(KeyError, lambda: e.material_cell("nose")) is not None, "material_cell unknown name: KeyError")
check(raises(IndexError, lambda: e.set_material_cell(2, 0)) is not None, "index 2 of 2 materials: IndexError")
check(raises(IndexError, lambda: e.set_material_cell("2", 0)) is not None, "an all-digit str is an index: IndexError")
check(raises(IndexError, lambda: e.set_material_cell(-1, 0)) is not None, "negative index: IndexError")
check(raises(IndexError, lambda: e.set_material_cell("face", 4)) is not None, "face cell 4 (4 cells): IndexError")
check(raises(IndexError, lambda: e.set_material_cell("body", 1)) is not None, "body cell 1 (1 cell): IndexError")
check(raises(IndexError, lambda: e.set_material_cell("face", -1)) is not None, "cell -1: IndexError")
check(raises(TypeError, lambda: e.set_material_cell("face", 1.0)) is not None, "float cell: TypeError")
check(raises(TypeError, lambda: e.set_material_cell(1.0, 1)) is not None, "float material: TypeError")
check(raises(TypeError, lambda: e.set_material_cell(True, 1)) is not None, "bool material: TypeError")
check(e.material_cells == {}, "refused calls set nothing")

# A material with no texture, and one with no UVs, refuse a cell.
nt = model(face_tex=None)
check(raises(ValueError, lambda: mcrfpy.Entity3D(model=nt).set_material_cell("face", 0)) is not None,
      "a material with no texture: ValueError")
nouv = M.from_mesh(VERTS, FACES, uvs=[UV, None], materials=[("body", BODY_TEX), ("plain", None)],
                   face_materials=[0, 1])
msg = raises(ValueError, lambda: mcrfpy.Entity3D(model=nouv).set_material_cell("plain", 0))
check(msg is not None and "UV" in msg, "a material with no UVs: ValueError (%s)" % msg)
# ... even under a texture override (it has a texture to draw then, but no UVs)
nouv.texture = FACE_TEX
check(raises(ValueError, lambda: mcrfpy.Entity3D(model=nouv).set_material_cell("plain", 0)) is not None,
      "no UVs under an override: ValueError")

# No model: stored, checked when a model is assigned.
e3 = mcrfpy.Entity3D()
e3.set_material_cell("face", 3)
e3.set_material_cell("nose", 1)
check(e3.material_cell("face") == 3 and e3.material_cells == {"face": 3, "nose": 1}, "no model: stored as given")
check(raises(KeyError, lambda: setattr(e3, "model", m)) is not None, "a model without 'nose': KeyError")
check(e3.model is None, "the refused model was not assigned")
e3.set_material_cell("nose", None)
check(raises(IndexError, lambda: setattr(e3, "model", model(face_tex=BODY_TEX))) is not None,
      "a model whose face texture lacks cell 3: IndexError")
e3.set_material_cell(1, 2)        # the same material by index: both stored until resolved
e3.model = m
check(e3.material_cells == {"face": 2}, "resolved: one entry per material, the later wins: %r" % e3.material_cells)
e3.model = None
check(e3.material_cell("face") == 2, "model = None keeps the cells")

# --- 7. from_mesh materials: argument errors -----------------------------------------------
def fm(**kw):
    return lambda: M.from_mesh(VERTS, FACES, uvs=[UV, UV], **kw)


check(raises(ValueError, fm(materials=[("a", None)])) is not None, "materials without face_materials: ValueError")
check(raises(ValueError, fm(face_materials=[0, 0])) is not None, "face_materials without materials: ValueError")
check(raises(ValueError, fm(materials=[("a", None)], face_materials=[0])) is not None, "one entry for two faces: ValueError")
check(raises(IndexError, fm(materials=[("a", None)], face_materials=[0, 1])) is not None, "index out of range: IndexError")
check(raises(ValueError, fm(materials=[("a", None), ("a", None)], face_materials=[0, 1])) is not None, "repeated name: ValueError")
check(raises(ValueError, fm(materials=[("", None)], face_materials=[0, 0])) is not None, "empty name: ValueError")
check(raises(ValueError, fm(materials=[("12", None)], face_materials=[0, 0])) is not None, "all-digit name: ValueError")
check(raises(TypeError, fm(materials=[("a", "tex")], face_materials=[0, 0])) is not None, "texture not a Texture: TypeError")
check(raises(TypeError, fm(materials=["a"], face_materials=[0, 0])) is not None, "material not a tuple: TypeError")
check(raises(TypeError, fm(materials=[("a", None)], face_materials=[0, 0.0])) is not None, "float index: TypeError")
check(raises(ValueError, lambda: M.from_mesh(VERTS, FACES, uvs=[UV, None], materials=[("a", FACE_TEX)],
                                             face_materials=[0, 0])) is not None,
      "a face of a textured material without uvs: ValueError")
check(m.mesh_count == 2, "one submesh per material: %d" % m.mesh_count)
one = M.from_mesh(VERTS, FACES, uvs=[UV, UV], materials=[("a", FACE_TEX), ("b", None)], face_materials=[0, 0])
check(one.mesh_count == 1, "faces of one material share a submesh: %d" % one.mesh_count)
check(one.textures[1] is None and one.textures[0] is not None, "Model3D.textures lists material textures")

# --- 8. glTF models: names, indices, sprite_index on material textures, the override ------
OUT = fx.build(tempfile.mkdtemp(prefix="mcrf_811_"))
g = M(os.path.join(OUT, "two_mat_static.glb"))   # left_mat (x -3..-0.5), right_mat (0.5..3), 2x2 PNGs
eg = mcrfpy.Entity3D(model=g)
eg.set_material_cell("left_mat", 0)                # a glTF texture is one cell (its whole image)
check(raises(IndexError, lambda: eg.set_material_cell("left_mat", 1)) is not None, "glTF material texture: one cell")
check(raises(KeyError, lambda: eg.set_material_cell("nope", 0)) is not None, "glTF unknown name: KeyError")
eg.sprite_index = 0                                # #742 on material textures (refused before #811)
check(eg.sprite_index == 0, "sprite_index 0 on a glTF model with material textures")
f = M(os.path.join(OUT, "factor.glb"))
ef = mcrfpy.Entity3D(model=f)
check(raises(ValueError, lambda: ef.set_material_cell("no_tex_cyan", 0)) is not None, "glTF material without texture: ValueError")
check(raises(ValueError, lambda: ef.set_material_cell(3, 0)) is not None, "unnamed, unused glTF material (no UVs): ValueError")
check(raises(KeyError, lambda: ef.set_material_cell("", 0)) is not None, "empty name: KeyError")
# The override's cells: cells are counted in the texture a material actually draws.
g.texture = FACE_TEX
vp = view()
e = entity(vp, g, 0.0)
e.set_material_cell("left_mat", 1)
img = shot()
check(cell(img, -1.75, 1)[0], "left_mat shows cell 1 of the override: %s" % (cell(img, -1.75, 1)[1],))
rq = [px(img, sx(1.75) + dx, 60 + dy) for dx, dy in ((-9, -9), (9, -9), (-9, 9), (9, 9))]
check(all(near(a_, b_) for a_, b_ in zip(rq, FACE_WHOLE)), "right_mat draws the whole override: %s" % rq)

# --- 9. a stale cell at draw time: that submesh is skipped and reported, the rest draws ----
if os.environ.get("MCRF_811_CHILD") == "1":
    vp = view()
    m = model()
    e = entity(vp, m, -3.0)
    e.set_material_cell("face", 3)
    m.texture = BODY_TEX               # an override with one cell: face cell 3 is gone
    shot()
    img = shot()                       # a second draw does not report it again
    print("FACE=%s BODY=%s" % (px(img, sx(-2), 60), px(img, sx(-4) - 5, 55)))
    sys.exit(0)

out = subprocess.run([sys.executable, "--headless", "--exec", os.path.abspath(__file__)],
                     env=dict(os.environ, MCRF_811_CHILD="1"), capture_output=True, text=True, timeout=120)
check(out.returncode == 0, "child ran (rc=%d): %s" % (out.returncode, out.stderr[-400:]))
check("material cell 3 of material 'face'" in out.stderr and "1 cells" in out.stderr,
      "the stale cell is reported: %r" % out.stderr.strip()[-300:])
check(out.stderr.count("material cell 3") == 1, "reported once")
line = [ln for ln in out.stdout.splitlines() if ln.startswith("FACE=")]
check(line and "FACE=(0, 0, 0)" in line[0], "the stale face submesh is not drawn: %s" % line)
check(line and "BODY=(0, 255, 255)" in line[0], "the body still draws (the override, cyan quadrant): %s" % line)

print("PASS")
sys.exit(0)
