"""#671 parts 2-3: MeshLayer.texture / sprite_sheet_layout / apply_texture_ranges work.

Before: MeshLayer::render never bound the layer's texture, and the setters had no Python
binding, so a layer texture could not be set, and a setter that did exist clamped bad values.
Now a textured layer draws its terrain from the sprite sheet, picking a cell by height, and
every misuse raises.

Ground truth is the screenshot: a terrain whose left half is low and right half is high, seen
from above, once untextured and then with a red|blue sheet. Pixels are classified by channel
dominance so lighting does not matter.
"""
import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # --exec does not
import mcrfpy  # noqa: E402
from mcrfpy import automation  # noqa: E402
from _png import read_png  # noqa: E402

TMP = tempfile.mkdtemp(prefix="mcrf671tex_")
failures = []
W, H = 512, 384


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def raises(exc, fn, *a, **kw):
    try:
        fn(*a, **kw)
    except exc as e:
        return str(e) or "(no message)"
    except Exception as e:
        print("     (raised %s: %s)" % (type(e).__name__, e))
        return None
    return None


def sheet(colors, name):
    """A (len(colors) * 16) x 16 sheet, one flat 16x16 cell per colour."""
    px = bytearray()
    for y in range(16):
        for c in colors:
            px += bytes(c + (255,)) * 16
    return mcrfpy.Texture.from_bytes(bytes(px), 16 * len(colors), 16, 16, 16, name=name)


RED, BLUE, GREEN = (220, 30, 30), (30, 60, 220), (30, 200, 30)
tex = sheet([RED, BLUE], "i671_rb")
tex3 = sheet([RED, BLUE, GREEN], "i671_rbg")

# Left half (x < 4) low, right half high; flat enough that lighting is even.
hm = mcrfpy.HeightMap((8, 8), fill=0.2)
for z in range(8):
    for x in range(4, 8):
        hm[x, z] = 0.8

scene = mcrfpy.Scene("i671tex")
vp = mcrfpy.Viewport3D(pos=(0, 0), size=(W, H), render_resolution=(W, H), fov=60.0,
                       camera_pos=(3.5, 9.0, 6.5), camera_target=(3.5, 0.0, 3.5),
                       bg_color=mcrfpy.Color(128, 128, 128))
vp.enable_vertex_snap = False
vp.enable_dither = False
vp.enable_fog = False
scene.children.append(vp)
layer = vp.add_layer("terrain")
layer.build_terrain(hm, y_scale=0.1)
scene.activate()


def shot():
    """A function (cx, cy) -> mean colour of the 9x9 patch there, over a fresh screenshot."""
    path = os.path.join(TMP, "f%d.png" % look.n)
    look.n += 1
    check(automation.screenshot(path) is True, "screenshot %s" % os.path.basename(path))
    w, h, ch, p = read_png(path)

    def patch(cx, cy):
        acc = [0, 0, 0]
        for y in range(cy - 4, cy + 5):
            for x in range(cx - 4, cx + 5):
                i = (y * w + x) * ch
                for k in range(3):
                    acc[k] += p[i + k]
        return tuple(a / 81.0 for a in acc)

    return patch


def look():
    """Mean colours of a patch over the low (left) and the high (right) half."""
    patch = shot()
    return patch(int(W * 0.35), H // 2), patch(int(W * 0.65), H // 2)


look.n = 0


def kind(c):
    r, g, b = c
    if max(c) - min(c) < 30:
        return "neutral"
    if r > 1.5 * max(g, b):
        return "red"
    if b > 1.5 * max(r, g):
        return "blue"
    if g > 1.5 * max(r, b):
        return "green"
    return "other"


# --- untextured: exactly as before -------------------------------------------------
left, right = look()
check(kind(left) == "neutral" and kind(right) == "neutral",
      "untextured layer is a neutral vertex-colour surface (%s, %s)" % (left, right))
check(layer.texture is None, "a new layer has texture None")

# --- the binding surface raises, never clamps -------------------------------------------
check(raises(TypeError, setattr, layer, "texture", "grass") is not None,
      "texture = <str> raises TypeError")
check(raises(TypeError, setattr, layer, "texture", 3) is not None, "texture = <int> raises TypeError")
check(layer.texture is None, "a refused texture set changes nothing")
check(raises(TypeError, delattr, layer, "texture") is not None, "del texture raises (set None instead)")
check(layer.sprite_sheet_layout is None, "a layer with no layout reports None")
for bad in ((0, 1), (1, 0), (-2, 1), (1,), (1, 2, 3), "ab", 3, (1.5, 1), (True, 1), None):
    check(raises((ValueError, TypeError), setattr, layer, "sprite_sheet_layout", bad) is not None,
          "sprite_sheet_layout = %r raises" % (bad,))
check(layer.sprite_sheet_layout is None, "a refused layout set changes nothing (no clamp to 1)")
msg = raises(ValueError, setattr, layer, "sprite_sheet_layout", (0, 1))
check(msg is not None and "positive" in msg, "the layout message says what is needed: %r" % msg)

# apply_texture_ranges without a layout
msg = raises(ValueError, layer.apply_texture_ranges, [(0.0, 1.0, 0)])
check(msg is not None and "sprite_sheet_layout" in msg, "no layout set raises, naming it: %r" % msg)

layer.sprite_sheet_layout = (2, 1)
check(layer.sprite_sheet_layout == (2, 1), "layout reads back")
msg = raises(ValueError, layer.apply_texture_ranges, [(0.0, 1.0, 0)])
check(msg is not None and "texture" in msg, "no texture set raises, naming it: %r" % msg)
layer.texture = tex   # the refusals below must be about their own input, not the missing texture
for bad, why in (([(0.0, 1.0, 2)], "index past the sheet"),
                 ([(0.0, 1.0, -1)], "negative index"),
                 ([(0.0, 1.0)], "2-tuple"),
                 ([(0.0, 1.0, 0, 9)], "4-tuple"),
                 ([(0.0, 1.0, 0.5)], "float index"),
                 ([("a", 1.0, 0)], "non-number height"),
                 ([(1.0, 0.0, 0)], "min > max"),
                 ([(0.0, float("nan"), 0)], "NaN height"),
                 ([], "no ranges"),
                 (5, "not a sequence"),
                 ([(0.0, 0.5, 0)], "heights 0.5..1 match no range")):
    check(raises((ValueError, TypeError), layer.apply_texture_ranges, bad) is not None,
          "apply_texture_ranges: %s raises" % why)
empty = mcrfpy.MeshLayer("empty")
empty.sprite_sheet_layout = (2, 1)
msg = raises(ValueError, empty.apply_texture_ranges, [(0.0, 1.0, 0)])
check(msg is not None and "build_terrain" in msg, "a layer with no terrain raises: %r" % msg)

# --- the texture draws -------------------------------------------------------------
check(layer.texture is tex or layer.texture == tex, "texture reads back")
layer.apply_texture_ranges([(0.0, 0.5, 0), (0.5, 1.0, 1)])
left, right = look()
check(kind(left) == "red", "low half samples sprite 0 (red): %s" % (left,))
check(kind(right) == "blue", "high half samples sprite 1 (blue): %s" % (right,))

# A refused call writes nothing: the same pixels afterwards
for bad in ([(0.0, 1.0, 2)], [(0.0, 0.5, 1)], [(0.0, 1.0)], [(0.0, 1.0, 0.5)], []):
    check(raises((ValueError, TypeError), layer.apply_texture_ranges, bad) is not None,
          "a refused apply_texture_ranges(%r) raises" % (bad,))
l2, r2 = look()
check(kind(l2) == "red" and kind(r2) == "blue" and l2 == left and r2 == right,
      "refused calls changed no pixel: %s, %s (was %s, %s)" % (l2, r2, left, right))

layer.apply_texture_ranges([(0.0, 0.5, 1), (0.5, 1.0, 0)])
left, right = look()
check(kind(left) == "blue" and kind(right) == "red",
      "swapping the sprite indices swaps the colours: %s, %s" % (left, right))

# --- no seams: a cell never samples its neighbour sprite ------------------------------------
# (This scan guards gross bleed only, e.g. a mis-ordered or mis-scaled UV write: textures are
# nearest-filtered, and a fragment centre always lands strictly inside its quad, so no fragment
# ever samples across a sprite edge with or without the inset. The inset itself is checked
# on the UV rectangles below, via _debug_quad_uvs.)
# The draw clamps to the whole sheet, so UVs on a cell's edge could pick the neighbour's first
# texel. Every cell of the terrain shows one sprite; no pixel of the interior (which holds many
# cell borders) may show the other one.
def bleed(expected_kind, other):
    patch_img = os.path.join(TMP, "seam%d.png" % bleed.n)
    bleed.n += 1
    check(automation.screenshot(patch_img) is True, "screenshot seam")
    w, h, ch, p = read_png(patch_img)
    bad = total = 0
    for y in range(int(H * 0.38), int(H * 0.62)):
        for x in range(int(W * 0.32), int(W * 0.68)):
            i = (y * w + x) * ch
            c = (p[i], p[i + 1], p[i + 2])
            total += 1
            if kind(c) != expected_kind:
                bad += 1
    return bad, total


bleed.n = 0
layer.build_terrain(mcrfpy.HeightMap((8, 8), fill=0.2), y_scale=0.1)
for idx, want in ((0, "red"), (1, "blue")):
    layer.apply_texture_ranges([(0.0, 1.0, idx)])
    bad, total = bleed(want, None)
    check(bad == 0, "sprite %d across every cell border: %d of %d pixels are not %s" % (idx, bad, total, want))
# vertically: a 1x2 sheet, red over blue
col = bytes(RED + (255,)) * 256 + bytes(BLUE + (255,)) * 256
layer.texture = mcrfpy.Texture.from_bytes(col, 16, 32, 16, 16, name="i671_col")
layer.sprite_sheet_layout = (1, 2)
for idx, want in ((0, "red"), (1, "blue")):
    layer.apply_texture_ranges([(0.0, 1.0, idx)])
    bad, total = bleed(want, None)
    check(bad == 0, "stacked sheet, sprite %d: %d of %d pixels are not %s" % (idx, bad, total, want))
layer.build_terrain(hm, y_scale=0.1)   # the two-level terrain again

layer.texture = tex3
layer.sprite_sheet_layout = (3, 1)
layer.apply_texture_ranges([(0.0, 0.5, 2), (0.5, 1.0, 1)])
left, right = look()
check(kind(left) == "green" and kind(right) == "blue",
      "a 3-cell layout picks cells 2 and 1 (green, blue): %s, %s" % (left, right))

# --- the sprite is upright and unmirrored inside a cell ------------------------------------
# One 16x16 sprite, quadrants TL red, TR blue, BL green, BR yellow, on one big terrain cell.
YELLOW = (220, 200, 30)
quad = bytearray()
for y in range(16):
    for x in range(16):
        quad += bytes(((RED if x < 8 else BLUE) if y < 8 else (GREEN if x < 8 else YELLOW)) + (255,))
layer.texture = mcrfpy.Texture.from_bytes(bytes(quad), 16, 16, 16, 16, name="i671_quad")
layer.sprite_sheet_layout = (1, 1)
layer.build_terrain(mcrfpy.HeightMap((2, 2), fill=0.5), y_scale=0.1, cell_size=7.0)
layer.apply_texture_ranges([(0.0, 1.0, 0)])
patch = shot()
cx, cy, dx, dy = W // 2, H // 2, int(W * 0.12), int(H * 0.10)
got = [kind(patch(cx - dx, cy - dy)), kind(patch(cx + dx, cy - dy)),
       kind(patch(cx - dx, cy + dy)), kind(patch(cx + dx, cy + dy))]
check(got[:3] == ["red", "blue", "green"] and got[3] == "other",
      "quadrants land top-left red, top-right blue, bottom-left green, bottom-right yellow: %s" % got)

# --- the layout must fit the texture, and its sprite count must fit an int --------------
# A layout finer than the texture would give a tile less than one texel: mirrored or
# collapsed sprites with no error before. A layout whose sprite count overflows an int
# multiply is refused too. Both are refused before any UV changes.
layer.texture = tex
layer.sprite_sheet_layout = (2, 1)
layer.build_terrain(hm, y_scale=0.1)
layer.apply_texture_ranges([(0.0, 1.0, 0)])
uvs_before = layer._debug_quad_uvs()
for bad_layout, why, want in (((64, 1), "64 columns on a 32px-wide sheet", "finer than the"),
                        ((2, 32), "32 rows on a 16px-tall sheet", "finer than the"),
                        ((2147483647, 2), "a sprite count that overflows an int", "more than the")):
    layer.sprite_sheet_layout = bad_layout
    msg = raises(ValueError, layer.apply_texture_ranges, [(0.0, 1.0, 0)])
    check(msg is not None and "sprite sheet layout" in msg and want in msg,
          "layout %s refused by the %s check (%s): %r" % (bad_layout, want, why, msg))
    check(layer._debug_quad_uvs() == uvs_before,
          "a refused layout %s wrote no UVs" % (bad_layout,))
layer.sprite_sheet_layout = (2, 1)

# --- the half-texel inset, checked on the UVs themselves ---------------------------------
# Screenshots cannot see the inset (see the bleed scan's comment). The inset itself is
# checked here, on the UV rectangles the layer actually wrote: each quad's interval must
# sit inside one sprite cell by half a texel of the sheet, within 10% either way. With
# the inset removed the interval starts exactly on the cell edge, and with a whole-texel
# inset it sits a full texel in; both fail.
layer.build_terrain(hm, y_scale=0.1)
layer.apply_texture_ranges([(0.0, 0.5, 1), (0.5, 1.0, 0)])
quads = layer._debug_quad_uvs()
check(len(quads) == 49, "one UV rectangle per terrain quad: got %d" % len(quads))
tex_w, tex_h = 32, 16
cols, rows = 2, 1
inset_u, inset_v = 0.5 / tex_w, 0.5 / tex_h
cell_u, cell_v = 1.0 / cols, 1.0 / rows
ok_inset = True
for (u0, v0, u1, v1) in quads:
    ku = min(cols - 1, max(0, int(u0 // cell_u)))
    kv = min(rows - 1, max(0, int(v0 // cell_v)))
    if not (u0 >= ku * cell_u + inset_u * 0.9 and u0 <= ku * cell_u + inset_u * 1.1 and
            u1 >= (ku + 1) * cell_u - inset_u * 1.1 and u1 <= (ku + 1) * cell_u - inset_u * 0.9 and
            v0 >= kv * cell_v + inset_v * 0.9 and v0 <= kv * cell_v + inset_v * 1.1 and
            v1 >= (kv + 1) * cell_v - inset_v * 1.1 and v1 <= (kv + 1) * cell_v - inset_v * 0.9):
        ok_inset = False
        break
check(ok_inset, "every quad's UVs sit inside one sprite cell by half a texel, within 10%")

# --- removing the texture restores the untextured look -----------------------------------
layer.texture = None
check(layer.texture is None, "texture = None clears it")
left, right = look()
check(kind(left) == "neutral" and kind(right) == "neutral",
      "texture = None draws as an untextured layer again (%s, %s)" % (left, right))

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
