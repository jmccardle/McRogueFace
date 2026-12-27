"""#805: the glTF loader imports each material's baseColorTexture (and baseColorFactor).

Fixtures come from tests/fixtures/build_textured_models.py, written into a scratch directory
(nothing binary is committed). Camera at (0, 0, 10) looking at the origin, flat white light:
one world unit is about 10.39 pixels, screen right is +x, up is +y; quads face +z.

Covers: each material draws its own texture (static and skinned, embedded PNG, external PNG and
JPEG by relative and percent-encoded URI, a data: URI); material_names / textures; the
Model3D.texture override and its None restore; baseColorFactor (with and without a texture,
times COLOR_0); KHR_materials_unlit; sampler wrapS/wrapT (REPEAT, CLAMP_TO_EDGE,
MIRRORED_REPEAT); and every load failure raising RuntimeError naming the file and material.
"""
import os
import sys
import tempfile

import mcrfpy

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "fixtures"))
from _vp3d_pixels import make_viewport, shot, px, check  # noqa: E402
import build_textured_models as fx  # noqa: E402

OUT = fx.build(tempfile.mkdtemp(prefix="mcrf_805_"))
M = mcrfpy.Model3D
FLAT = dict(light_color=(0, 0, 0), ambient_color=(255, 255, 255))
SCALE = 10.39   # pixels per world unit at the test camera
RED, GREEN, BLUE, YELLOW = (255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0)
MAGENTA, WHITE, BLACK = (255, 0, 255), (255, 255, 255), (0, 0, 0)
n = [0]


def path(name):
    return os.path.join(OUT, name)


def view(**kw):
    n[0] += 1
    return make_viewport("mt%d" % n[0], (0, 0, 10), (0, 0, 0), **dict(FLAT, **kw))


def at(x, y):
    """Screen pixel holding world (x, y, 0)."""
    return int(80 + x * SCALE), int(60 - y * SCALE)


def near(a, b, tol=10):
    return all(abs(p - q) <= tol for p, q in zip(a, b))


def draw(model, **kw):
    vp = view(**kw)
    vp.add_mesh("m", model, (0, 0, 0))
    return shot()


def expect(img, x, y, colour, what):
    c = px(img, *at(x, y))
    check(near(c, colour), "%s: %s, expected %s" % (what, c, colour))


def two_mat_pixels(img, label, right_is_jpeg=False):
    expect(img, -1.75, 0.6, RED, label + " left_mat top row red")
    expect(img, -1.75, -0.6, GREEN, label + " left_mat bottom row green")
    if right_is_jpeg:
        expect(img, 1.1, 0.0, RED, label + " right_mat (JPEG) left half red")
        expect(img, 2.4, 0.0, BLUE, label + " right_mat (JPEG) right half blue")
    else:
        expect(img, 1.1, 0.0, BLUE, label + " right_mat left column blue")
        expect(img, 2.4, 0.0, YELLOW, label + " right_mat right column yellow")


# 1. Each material draws its own embedded texture, static and skinned.
static = M(path("two_mat_static.glb"))
skinned = M(path("two_mat_skinned.glb"))
check(skinned.has_skeleton and not static.has_skeleton, "fixtures: one skinned, one static")
two_mat_pixels(draw(static), "static")
two_mat_pixels(draw(skinned), "skinned")

# 2. material_names and textures, by material index.
check(static.material_names == ("left_mat", "right_mat"), "material_names %r" % (static.material_names,))
tex = static.textures
check(isinstance(tex, tuple) and len(tex) == 2 and all(isinstance(t, mcrfpy.Texture) for t in tex),
      "textures is a tuple of two Textures: %r" % (tex,))
check(static.textures[0] is static.textures[0], "textures[i] is the same object each read")
check((tex[0].sprite_width, tex[0].sprite_height) == (2, 2) and tex[0].sprite_count == 1,
      "left_mat's texture is the 2x2 image, one sprite")
check(static.texture is None, "no override after loading: texture is None")
try:
    static.textures = ()
    check(False, "textures is read-only")
except (AttributeError, TypeError):
    pass
fac = M(path("factor.glb"))
check(fac.material_names == ("white_magenta", "no_tex_cyan", "third", ""),
      "an unnamed material is '': %r" % (fac.material_names,))
check(isinstance(fac.textures[0], mcrfpy.Texture) and fac.textures[1:] == (None, None, None),
      "materials without a texture are None: %r" % (fac.textures,))
check(M.cube().material_names == () and M.cube().textures == (), "a primitive has no materials")

# 3. External images: a relative PNG URI in a subdirectory and a percent-encoded JPEG URI.
ext = M(path("two_mat_external.gltf"))
check(ext.material_names == ("left_mat", "right_mat"), "external: material names")
two_mat_pixels(draw(ext), "external", right_is_jpeg=True)

# 4. The override: Model3D.texture replaces every mesh's texture; None restores the imported.
override = mcrfpy.Texture.from_bytes(bytes([255, 0, 255, 255] * 4), 2, 2, 2, 2)
static.texture = override
check(static.texture is override, "texture reads back the override")
check(static.textures[0] is tex[0], "the override does not replace the imported textures")
img = draw(static)
for x, y in ((-1.75, 0.6), (-1.75, -0.6), (1.1, 0.0), (2.4, 0.0)):
    expect(img, x, y, MAGENTA, "override at (%s, %s)" % (x, y))
skinned.texture = override
img = draw(skinned)
expect(img, -1.75, 0.6, MAGENTA, "skinned override left")
expect(img, 2.4, 0.0, MAGENTA, "skinned override right")
static.texture = None
skinned.texture = None
check(static.texture is None, "None clears the override")
two_mat_pixels(draw(static), "restored static")
two_mat_pixels(draw(skinned), "restored skinned")

# 5. baseColorFactor: times the texture (white -> magenta), times COLOR_0 without a texture
#    (yellow x cyan = green); a primitive with no material is white.
img = draw(fac)
expect(img, -2.0, 0.0, MAGENTA, "white texture x factor (1, 0, 1)")
expect(img, 0.0, 0.0, GREEN, "COLOR_0 yellow x factor (0, 1, 1)")
expect(img, 2.0, 0.0, WHITE, "no material: white")
# The override applies to every mesh with UVs, including those whose material has no texture;
# the factor still multiplies it.
fac.texture = mcrfpy.Texture.from_bytes(bytes([255, 255, 255, 255] * 4), 2, 2, 2, 2)
img = draw(fac)
expect(img, -2.0, 0.0, MAGENTA, "white override x factor (1, 0, 1)")
expect(img, 0.0, 0.0, GREEN, "white override on the untextured material: still green")
fac.texture = None

# 6. KHR_materials_unlit: the light faces away from both quads, so the lit one is ambient only.
img = draw(M(path("unlit.glb")), light_color=(195, 195, 195), ambient_color=(60, 60, 60),
           light_dir=(0, 0, 1))
lit_c, unlit_c = px(img, *at(-1.75, 0.0)), px(img, *at(1.75, 0.0))
check(near(lit_c, (60, 60, 60)), "lit material, light behind it: ambient only %s" % (lit_c,))
check(near(unlit_c, WHITE), "KHR_materials_unlit material: ambient + light colour %s" % (unlit_c,))

# 7. Sampler wrap modes: u runs 0..2 across each quad over a red|green texture.
img = draw(M(path("wrap.glb")))
quads = ((-3.5, -1.5, "repeat", (RED, GREEN, RED, GREEN)),
         (-1.0, 1.0, "clamp", (RED, GREEN, GREEN, GREEN)),
         (1.5, 3.5, "mirror", (RED, GREEN, GREEN, RED)))
for x0, x1, name, colours in quads:
    for k, colour in enumerate(colours):
        x = x0 + (x1 - x0) * (2 * k + 1) / 8.0
        expect(img, x, 0.0, colour, "%s wrap, quarter %d" % (name, k))
wt = M(path("wrap.glb")).textures
check(wt[0] is wt[1] and wt[1] is wt[2], "materials naming one image share one Texture")
# The wrap belongs to the mesh's material, so the override samples with it too.
wrapm = M(path("wrap.glb"))
wrapm.texture = mcrfpy.Texture.from_bytes(bytes([0, 0, 255, 255, 255, 255, 0, 255]), 2, 1, 2, 1)
img = draw(wrapm)
expect(img, -3.5 + 2.0 * 5 / 8, 0.0, BLUE, "override keeps the material's REPEAT")
expect(img, -1.0 + 2.0 * 5 / 8, 0.0, YELLOW, "override keeps the material's CLAMP_TO_EDGE")

# 8. Every failure raises RuntimeError naming the model file, the material and the cause.
for name, (_, cause) in fx.FAILURES.items():
    try:
        M(path(name))
        check(False, "%s loads without an error" % name)
    except RuntimeError as e:
        msg = str(e)
        check(name in msg and "bad_mat" in msg and cause in msg,
              "%s raises RuntimeError: %s" % (name, msg))

print("PASS")
sys.exit(0)
