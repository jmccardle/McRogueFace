"""#742: Entity3D.sprite_index draws one cell of its model's texture (a flipbook).

The model's 0..1 UVs map into the cell sprite_index names (row-major, as Billboard counts),
clamped to it, per draw: entities sharing one Model3D each draw their own cell. None (the
default) draws the whole texture, as every textured model did before.

Camera at (0, 0, 10) looking at the origin; one world unit is about 10.4 pixels. Each entity
is a 2 x 2 quad: the one at x = -2.5 is centred on pixel (54, 60), the one at x = +2.5 on
(106, 60).

Validation: out of range for the model's texture raises IndexError (as Billboard does); a
model with no texture raises ValueError; no model stores the index and the model assignment
checks it. A shared model's texture changed under an entity is reported at draw time on
stderr (checked in a child process) and that entity's model is not drawn.
"""
import os
import subprocess
import sys

import mcrfpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _vp3d_pixels import make_viewport, shot, px, check  # noqa: E402

M = mcrfpy.Model3D
FLAT = dict(light_color=(0, 0, 0), ambient_color=(255, 255, 255))
RED, GREEN, BLUE, WHITE = (255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 255)
CYAN, MAGENTA, YELLOW, GREY = (0, 255, 255), (255, 0, 255), (255, 255, 0), (128, 128, 128)
CELLS = (RED, GREEN, BLUE, WHITE)   # cell 0 top-left, 1 top-right, 2 bottom-left, 3 bottom-right
# Each cell has internal structure: its left half is CELLS[i], its right half ALTS[i], so a cell
# whose 0..1 UVs were clamped onto it rather than mapped (one colour smeared over most of the
# quad) is told apart from a mapped one.
ALTS = (CYAN, MAGENTA, YELLOW, GREY)


def near(a, b, tol=10):
    return all(abs(x - y) <= tol for x, y in zip(a, b))


def atlas_2x2():
    """32 x 32 texture of 16 x 16 cells: red, green / blue, white, each with its right half
    cyan, magenta / yellow, grey."""
    rows = []
    for y in range(32):
        for x in range(32):
            cell = (y // 16) * 2 + (x // 16)
            rows.append((CELLS if x % 16 < 8 else ALTS)[cell] + (255,))
    return mcrfpy.Texture.from_bytes(bytes(c for p in rows for c in p), 32, 32, 16, 16)


QUAD_V = [(-1, -1, 0), (1, -1, 0), (1, 1, 0), (-1, 1, 0)]   # BL, BR, TR, TL
QUAD_UV = [[(0, 1), (1, 1), (1, 0), (0, 0)]]                # image top-left at TL


def quad(tex, skinned=False):
    kw = dict(uvs=QUAD_UV, texture=tex)
    if skinned:
        kw.update(bones=[("root", -1)], joints=[(0,)] * 4, weights=[(1.0,)] * 4)
    return M.from_mesh(QUAD_V, [(0, 1, 2, 3)], **kw)


n = [0]


def view():
    n[0] += 1
    return make_viewport("sc%d" % n[0], (0, 0, 10), (0, 0, 0), **FLAT)


def entity(vp, model, x, **kw):
    e = mcrfpy.Entity3D(model=model, **kw)
    vp.entities.append(e)
    e.world_x, e.world_y, e.world_z = x, 0.0, 0.0
    return e


LEFT, RIGHT = 54, 106
# Sample points inside one quad relative to its centre (the quad is about 21 px wide): a column
# just left and right of the middle and one near each edge, each at three heights. The left
# half of the quad shows the cell's left half (CELLS[i]), the right half ALTS[i]; a cell that
# bled (no clamp), was clamped rather than mapped, or a wrong mapping shows another colour.
LEFT_OFFS = [(dx, dy) for dx in (-8, -3) for dy in (-8, 0, 8)]
RIGHT_OFFS = [(dx, dy) for dx in (3, 8) for dy in (-8, 0, 8)]


def cell_colour_everywhere(img, cx, cell):
    """Cell `cell` (an index) drawn over the whole quad centred on screen x cx."""
    got_l = [px(img, cx + dx, 60 + dy) for dx, dy in LEFT_OFFS]
    got_r = [px(img, cx + dx, 60 + dy) for dx, dy in RIGHT_OFFS]
    ok = all(near(g, CELLS[cell]) for g in got_l) and all(near(g, ALTS[cell]) for g in got_r)
    return ok, (got_l, got_r)


# The whole texture at (-6, -6), (6, -6), (-6, 6), (6, 6) from a quad's centre: u or v 0.21 is
# the left half of the left cells, 0.79 the right half of the right cells.
WHOLE = (RED, MAGENTA, BLUE, GREY)


# --- 1. the default is None and draws the whole texture (compatibility) -------------------
tex = atlas_2x2()
check(tex.sprite_count == 4, "test atlas has 4 cells")
for skinned in (False, True):
    vp = view()
    m = quad(tex, skinned)
    e = entity(vp, m, -2.5)
    check(e.sprite_index is None, "default sprite_index is None (skinned=%s)" % skinned)
    img = shot()
    got = [px(img, LEFT + dx, 60 + dy) for dx, dy in ((-6, -6), (6, -6), (-6, 6), (6, 6))]
    check(all(near(g, w) for g, w in zip(got, WHOLE)),
          "None draws the whole texture: TL red, TR magenta, BL blue, BR grey (skinned=%s): %s"
          % (skinned, got))

# --- 2. two entities, one model, two cells (static, skinned rest pose, skinned posed) -----
for mode in ("static", "skinned", "posed"):
    for li, ri in ((0, 3), (1, 2), (3, 0)):
        vp = view()
        m = quad(tex, mode != "static")
        a = entity(vp, m, -2.5, sprite_index=li)
        b = entity(vp, m, 2.5)
        b.sprite_index = ri
        if mode == "posed":
            for ent in (a, b):
                ent.set_bone_pose("root", rotation=(0.0, 0.0, 0.0, 1.0))
        img = shot()
        ok_l, got_l = cell_colour_everywhere(img, LEFT, li)
        ok_r, got_r = cell_colour_everywhere(img, RIGHT, ri)
        check(ok_l, "%s: left entity draws cell %d mapped (%s | %s): %s" % (mode, li, CELLS[li], ALTS[li], got_l))
        check(ok_r, "%s: right entity draws cell %d mapped (%s | %s): %s" % (mode, ri, CELLS[ri], ALTS[ri], got_r))

# --- 3. a cell does not leak into the next draw: a None entity after a celled one ---------
vp = view()
m = quad(tex)
entity(vp, m, -2.5, sprite_index=3)
entity(vp, m, 2.5)
img = shot()
got = [px(img, RIGHT + dx, 60 + dy) for dx, dy in ((-6, -6), (6, -6), (-6, 6), (6, 6))]
check(all(near(g, w) for g, w in zip(got, WHOLE)),
      "the entity drawn after a celled one draws the whole texture: %s" % (got,))
check(cell_colour_everywhere(img, LEFT, 3)[0], "and the celled one stays cell 3")

# --- 4. setting back to None draws the whole texture again ---------------------------------
vp = view()
e = entity(vp, quad(tex), -2.5, sprite_index=1)
check(cell_colour_everywhere(shot(), LEFT, 1)[0], "cell 1 green | magenta")
e.sprite_index = None
check(e.sprite_index is None, "sprite_index = None reads back None")
img = shot()
check(near(px(img, LEFT - 6, 54), RED) and near(px(img, LEFT + 6, 66), GREY),
      "None again: whole texture")


# --- 5. validation -------------------------------------------------------------------------
def raises(exc, fn):
    try:
        fn()
    except exc as err:
        return str(err)
    except Exception as err:  # noqa: BLE001
        print("    (raised %s: %s)" % (type(err).__name__, err))
        return None
    return None


def setter(obj, name, v):
    return lambda: setattr(obj, name, v)


m = quad(tex)
e = mcrfpy.Entity3D(model=m)
for bad in (4, 5, 10 ** 6):
    msg = raises(IndexError, setter(e, "sprite_index", bad))
    check(msg is not None and "4" in msg, "sprite_index = %d with 4 cells: IndexError (%s)" % (bad, msg))
check(raises(IndexError, setter(e, "sprite_index", -1)) is not None, "sprite_index = -1: IndexError")
check(raises(TypeError, setter(e, "sprite_index", 1.0)) is not None, "sprite_index = 1.0: TypeError")
check(raises(TypeError, setter(e, "sprite_index", "1")) is not None, "sprite_index = '1': TypeError")
check(e.sprite_index is None, "rejected assignments left sprite_index None")
e.sprite_index = 3
check(e.sprite_index == 3, "sprite_index = 3 (last cell) accepted")
check(raises(IndexError, lambda: mcrfpy.Entity3D(model=m, sprite_index=4)) is not None,
      "Entity3D(model=, sprite_index=4): IndexError")
check(mcrfpy.Entity3D(model=m, sprite_index=None).sprite_index is None,
      "Entity3D(sprite_index=None) is None")

# A model with no texture (or no UVs: such a model refuses a texture) has no cells.
plain = M.from_mesh(QUAD_V, [(0, 1, 2, 3)])
e2 = mcrfpy.Entity3D(model=plain)
msg = raises(ValueError, setter(e2, "sprite_index", 0))
check(msg is not None and "texture" in msg, "untextured model: ValueError naming the texture (%s)" % msg)
e2.sprite_index = None   # None is always fine

# No model yet: stored, checked when a model is assigned.
e3 = mcrfpy.Entity3D()
e3.sprite_index = 7
check(e3.sprite_index == 7, "no model: any index >= 0 is stored")
check(raises(IndexError, setter(e3, "model", m)) is not None, "assigning a 4-cell model under index 7: IndexError")
check(e3.model is None, "the rejected model was not assigned")
check(raises(ValueError, setter(e3, "model", plain)) is not None, "assigning an untextured model under index 7: ValueError")
e3.sprite_index = 2
e3.model = m
check(e3.model is not None and e3.sprite_index == 2, "a model that holds the cell is accepted")
e3.model = None
check(e3.sprite_index == 2, "model = None keeps the index")

# animate(): ends are checked as assignment checks them; a None start cannot interpolate.
e4 = mcrfpy.Entity3D(model=m)
check(raises(ValueError, lambda: e4.animate("sprite_index", 3, 1.0)) is not None,
      "animate to an int from None: ValueError (no start cell)")
e4.sprite_index = 0
check(raises(IndexError, lambda: e4.animate("sprite_index", 4, 1.0)) is not None,
      "animate to 4 (4 cells): IndexError")
e4.animate("sprite_index", 3, 1.0, delta=True)   # 0 + 3 = 3: in range
e4.sprite_index = 2
check(raises(IndexError, lambda: e4.animate("sprite_index", 2, 1.0, delta=True)) is not None,
      "animate delta 2 from 2 (ends at 4): IndexError")
check(raises(IndexError, lambda: e4.animate("sprite_index", [0, 1, 5], 1.0)) is not None,
      "a frame list with an out-of-range frame: IndexError")
e4.sprite_index = None
e4.animate("sprite_index", [0, 1, 2, 3], 1.0)   # a frame list needs no start cell
mcrfpy.step(0.01)
check(e4.sprite_index == 0, "frame list from None starts at its first frame: %r" % e4.sprite_index)

# --- 6. an animated sprite_index steps cells across step() calls ---------------------------
vp = view()
e = entity(vp, quad(tex, skinned=True), -2.5)
# A frame list shows frame floor(t * (n - 1)), the last one at the end: over 3 s, frames 0, 1
# and 2 at 0.5, 1.5 and 2.5 s, and 3 once it has finished.
e.animate("sprite_index", [0, 1, 2, 3], 3.0)
seen = []
for dt in (0.5, 1.0, 1.0, 1.0):
    mcrfpy.step(dt)
    seen.append(e.sprite_index)
    img = shot()
    ok, got = cell_colour_everywhere(img, LEFT, e.sprite_index)
    check(ok, "animated frame %r draws its cell: %s" % (e.sprite_index, got))
check(seen == [0, 1, 2, 3], "the flipbook stepped through every cell: %s" % seen)

vp = view()
e = entity(vp, quad(tex), -2.5, sprite_index=0)
e.animate("sprite_index", 3, 3.0)
vals = []
for _ in range(4):
    vals.append(e.sprite_index)
    check(cell_colour_everywhere(shot(), LEFT, e.sprite_index)[0],
          "int animation at %r draws its cell" % e.sprite_index)
    mcrfpy.step(1.0)
vals.append(e.sprite_index)
check(vals[0] == 0 and vals[-1] == 3 and vals == sorted(vals), "int animation 0 -> 3: %s" % vals)

# --- 6a. int ends are checked again when an animation starts; nothing hides a shrunk texture
# (a) a chain step built while sprite_index was 0 starts after it became None: no cell to
# interpolate from.
e = mcrfpy.Entity3D(model=quad(tex), sprite_index=0)
chain = mcrfpy.AnimationChain((e, "sprite_index", 3, 0.5))
e.sprite_index = None
check(raises(ValueError, lambda: chain.start()) is not None,
      "a chain step starting from None: ValueError at start()")
check(e.sprite_index is None, "and it wrote nothing")
# (b) a queued delta animation validated as 0 + 3 starts at 1: its end (4) is out of range.
e = mcrfpy.Entity3D(model=quad(tex), sprite_index=0)
e.animate("sprite_index", 1, 0.5)
e.animate("sprite_index", 3, 0.5, delta=True, conflict_mode="queue")   # 0 + 3: fine now
err = None
try:
    for _ in range(4):
        mcrfpy.step(0.25)
except IndexError as exc:
    err = exc
check(err is not None, "the queued delta animation whose end became 4 raises IndexError when it starts")
check(e.sprite_index == 1, "and never writes (not clamped to 3): %r" % e.sprite_index)
# (c) the shared texture shrinks mid-animation: the value is not clamped to the new texture
# (that would hide it); the draw reports it (section 7).
m = quad(tex)
e = mcrfpy.Entity3D(model=m, sprite_index=0)
e.animate("sprite_index", 3, 1.0)
mcrfpy.step(0.5)
m.texture = mcrfpy.Texture.from_bytes(bytes([255, 255, 0, 255]) * (16 * 32), 32, 16, 16, 16)  # 2 cells
for _ in range(3):
    mcrfpy.step(0.25)
check(e.sprite_index == 3, "a texture that shrank mid-animation is not hidden by a clamp: %r" % e.sprite_index)
# An overshooting easing stays between the checked ends.
e = mcrfpy.Entity3D(model=quad(tex), sprite_index=1)
e.animate("sprite_index", 3, 1.0, mcrfpy.Easing.EASE_IN_OUT_BACK)
seen = []
for _ in range(10):
    mcrfpy.step(0.1)
    seen.append(e.sprite_index)
check(all(1 <= v <= 3 for v in seen) and seen[-1] == 3, "back easing kept within 1..3: %s" % seen)

# --- 6b. a cell under a material's wrap: the UV wraps within the cell, then maps --------
# wrap.glb: three quads, u 0..2 across each, materials REPEAT, CLAMP_TO_EDGE, MIRRORED_REPEAT.
# Override: a 4 x 1 texture of 2 x 1 cells, cell 0 = red|green, cell 1 = blue|yellow. With
# sprite_index 1, each quad's quarters read the wrapped u (0..2) inside cell 1: repeat
# B Y B Y, clamp B Y Y Y, mirror B Y Y B. Wrapping the atlas coordinate instead (the bug)
# made repeat B Y B B.
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "fixtures"))
import tempfile  # noqa: E402
import build_textured_models as fx  # noqa: E402

WOUT = fx.build(tempfile.mkdtemp(prefix="mcrf_742w_"))
YELLOW = (255, 255, 0)
# Static only: wrap.glb is static, and the wrap and the cell mapping are both in the one
# fragment shader that the skinned program shares.
if True:
    wm = M(os.path.join(WOUT, "wrap.glb"))
    wm.texture = mcrfpy.Texture.from_bytes(bytes([255, 0, 0, 255, 0, 255, 0, 255,
                                                  0, 0, 255, 255, 255, 255, 0, 255]), 4, 1, 2, 1)
    check(wm.texture.sprite_count == 2, "override has 2 cells")
    vp = view()
    e = entity(vp, wm, 0.0, sprite_index=1)
    img = shot()
    for x0, x1, name, colours in ((-3.5, -1.5, "repeat", (BLUE, YELLOW, BLUE, YELLOW)),
                                  (-1.0, 1.0, "clamp", (BLUE, YELLOW, YELLOW, YELLOW)),
                                  (1.5, 3.5, "mirror", (BLUE, YELLOW, YELLOW, BLUE))):
        got = []
        for k in range(4):
            wx = x0 + (x1 - x0) * (2 * k + 1) / 8.0
            got.append(px(img, int(80 + wx * 10.39), 60))
        check(all(near(g, c) for g, c in zip(got, colours)),
              "%s wrap inside cell 1: %s, expected %s" % (name, got, colours))

# --- 7. a shared model's texture changed under an entity: reported at draw, not drawn ------
if os.environ.get("MCRF_742_CHILD") == "1":
    vp = view()
    m = quad(tex)
    a = entity(vp, m, -2.5, sprite_index=3)
    b = entity(vp, m, 2.5, sprite_index=0)
    m.texture = mcrfpy.Texture.from_bytes(bytes([255, 255, 0, 255]) * (16 * 32), 32, 16, 16, 16)  # 2 cells
    shot()
    img = shot()   # a second draw does not report it again
    print("LEFT=%s RIGHT=%s" % (px(img, LEFT, 60), px(img, RIGHT, 60)))
    sys.exit(0)

out = subprocess.run([sys.executable, "--headless", "--exec", os.path.abspath(__file__)],
                     env=dict(os.environ, MCRF_742_CHILD="1"), capture_output=True, text=True,
                     timeout=60)
check(out.returncode == 0, "child ran (rc=%d): %s" % (out.returncode, out.stderr[-400:]))
check("sprite_index 3" in out.stderr and "2 cells" in out.stderr,
      "the out-of-range cell is reported on stderr: %r" % out.stderr.strip()[-300:])
check(out.stderr.count("sprite_index 3") == 1, "reported once")
line = [ln for ln in out.stdout.splitlines() if ln.startswith("LEFT=")]
check(line and "LEFT=(0, 0, 0)" in line[0], "the out-of-range entity's model is not drawn: %s" % line)
check(line and "RIGHT=(255, 255, 0)" in line[0], "the in-range entity still draws cell 0: %s" % line)

print("PASS")
sys.exit(0)
