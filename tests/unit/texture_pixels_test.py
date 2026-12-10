"""#515: Texture.pixels(), Texture.copy(), Texture.tinted(color).

Every texture keeps a CPU copy of its pixels (an sf::Image mirror), so these work
without reading back from the GPU and give the same bytes on every backend.
Runs headless: no frame is stepped and nothing is drawn, except the snapshot case,
whose Sprite(snapshot=...) renders once by construction.
"""
import mcrfpy
import os
import struct
import sys
import tempfile
import zlib

errors = []


def check(name, condition, msg=""):
    if condition:
        print(f"  PASS: {name}")
    else:
        errors.append(f"{name} {msg}")
        print(f"  FAIL: {name} {msg}")


def raises(name, exc, fn):
    try:
        fn()
    except exc as e:
        print(f"  PASS: {name} ({type(e).__name__}: {e})")
        return
    except Exception as e:
        errors.append(f"{name}: expected {exc.__name__}, got {type(e).__name__}: {e}")
        print(f"  FAIL: {name}: expected {exc.__name__}, got {type(e).__name__}: {e}")
        return
    errors.append(f"{name}: no exception")
    print(f"  FAIL: {name}: no exception")


def write_png(path, width, height, rgba):
    """A minimal RGBA8 PNG (stdlib only), so the test owns the expected bytes."""
    def chunk(kind, data):
        body = kind + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)
    raw = b"".join(b"\x00" + rgba[y * width * 4:(y + 1) * width * 4] for y in range(height))
    png = (b"\x89PNG\r\n\x1a\n"
           + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(raw))
           + chunk(b"IEND", b""))
    with open(path, "wb") as f:
        f.write(png)


def mul(a, b):
    return (a * b + 127) // 255


# ---- pixels() of a known file ----
print("=== pixels(): a known file ===")
W, H = 3, 2
# Row 0: red, green, blue; row 1: half-alpha white, transparent, grey.
known = bytes([255, 0, 0, 255,   0, 255, 0, 255,   0, 0, 255, 255,
               255, 255, 255, 128,   0, 0, 0, 0,   100, 100, 100, 255])
with tempfile.TemporaryDirectory() as d:
    path = os.path.join(d, "known.png")
    write_png(path, W, H, known)
    ftex = mcrfpy.Texture(path, 1, 1)
    px = ftex.pixels()
check("pixels() returns bytes", type(px) is bytes, f"got {type(px).__name__}")
check("pixels() length is width*height*4", len(px) == W * H * 4, f"got {len(px)}")
check("pixels() of a file are its RGBA, row-major top-to-bottom", px == known,
      f"got {list(px)}")
check("pixels() is a fresh copy each call", ftex.pixels() == px and ftex.pixels() is not px)

# The default texture (a file) is mirrored too.
dt = mcrfpy.default_texture
check("default_texture pixels length",
      len(dt.pixels()) == dt.sheet_width * dt.sprite_width * dt.sheet_height * dt.sprite_height * 4)

# ---- pixels() of the other constructors ----
print("\n=== pixels(): from_bytes / composite / hsl_shift ===")
red = bytes([255, 0, 0, 255] * 4)
red_tex = mcrfpy.Texture.from_bytes(red, 2, 2, 1, 1)
check("from_bytes pixels round-trip", red_tex.pixels() == red)
green_half = bytes([0, 255, 0, 255, 0, 0, 0, 0] * 2)
comp = mcrfpy.Texture.composite([red_tex, mcrfpy.Texture.from_bytes(green_half, 2, 2, 1, 1)], 1, 1)
check("composite pixels (opaque over, transparent skipped)",
      comp.pixels() == bytes([0, 255, 0, 255, 255, 0, 0, 255] * 2), f"got {list(comp.pixels())}")
grey = mcrfpy.Texture.from_bytes(bytes([128, 128, 128, 77] * 4), 2, 2, 2, 2)
check("hsl_shift(0) of grey keeps its pixels", grey.hsl_shift(0.0).pixels() == grey.pixels(),
      f"got {list(grey.hsl_shift(0.0).pixels())[:4]}")

# ---- copy() ----
print("\n=== copy() ===")
src = mcrfpy.Texture.from_bytes(known, W, H, 1, 2, name="src")
cp = src.copy()
check("copy() returns a new Texture", isinstance(cp, mcrfpy.Texture) and cp is not src)
check("copy() has the same pixels", cp.pixels() == src.pixels())
check("copy() keeps the geometry",
      (cp.sprite_width, cp.sprite_height, cp.sheet_width, cp.sheet_height, cp.sprite_count, cp.source)
      == (src.sprite_width, src.sprite_height, src.sheet_width, src.sheet_height, src.sprite_count, src.source))
check("copy() is a distinct texture (hash)", hash(cp) != hash(src))
check("copy() of a copy is independent too", cp.copy().pixels() == known)
# Independence: deriving from either leaves the other untouched.
_ = cp.tinted((0, 0, 0, 0))
check("tinting a copy leaves the original", src.pixels() == known)
del src
check("copy() survives the original", cp.pixels() == known)

dfile = mcrfpy.Texture(dt.source, dt.sprite_width, dt.sprite_height,
                       display_size=(10, 12), display_origin=(3, 2))
dcopy = dfile.copy()
check("copy() keeps display bounds",
      (dcopy.display_width, dcopy.display_height, dcopy.display_offset_x, dcopy.display_offset_y)
      == (10, 12, 3, 2))

# ---- tinted() ----
print("\n=== tinted(color) ===")
white = mcrfpy.Texture.from_bytes(bytes([255, 255, 255, 255] * 4), 2, 2, 1, 1)
for c in [(255, 0, 0), (12, 200, 77), (0, 0, 0), (255, 255, 255)]:
    check(f"white x {c} == {c} exactly", white.tinted(c).pixels() == bytes(list(c) + [255]) * 4,
          f"got {list(white.tinted(c).pixels())[:4]}")

tex = mcrfpy.Texture.from_bytes(known, W, H, 1, 1)
for color in [(200, 100, 50, 255), (255, 255, 255, 128), (17, 254, 1, 3)]:
    out = tex.tinted(color).pixels()
    want = bytes(mul(known[i], color[i % 4]) for i in range(len(known)))
    check(f"tint {color}: out = (src*c + 127) // 255 per channel, alpha included", out == want,
          f"got {list(out)} want {list(want)}")

aa = mcrfpy.Texture.from_bytes(bytes([255, 255, 255, 64, 128, 128, 128, 200]), 2, 1, 1, 1)
check("grey anti-aliasing keeps its alpha under an opaque tint",
      aa.tinted((0, 255, 0)).pixels() == bytes([0, 255, 0, 64, 0, 128, 0, 200]),
      f"got {list(aa.tinted((0, 255, 0)).pixels())}")
check("tinted() accepts a Color", white.tinted(mcrfpy.Color(1, 2, 3, 4)).pixels() == bytes([1, 2, 3, 4]) * 4)
check("tinted() accepts a colour name", white.tinted("red").pixels() == bytes([255, 0, 0, 255]) * 4)
check("tinted() accepts a hex string", white.tinted("#00f").pixels() == bytes([0, 0, 255, 255]) * 4)
check("tinted() accepts a keyword", white.tinted(color=(9, 9, 9)).pixels() == bytes([9, 9, 9, 255]) * 4)
t = tex.tinted((1, 2, 3))
check("tinted() returns a new Texture with the same geometry",
      t is not tex and (t.sprite_width, t.sprite_height, t.sheet_width, t.sheet_height)
      == (tex.sprite_width, tex.sprite_height, tex.sheet_width, tex.sheet_height))
check("tinted() leaves the source untouched", tex.pixels() == known)

print("\n=== tinted(): bad colours raise ===")
raises("component above 255", ValueError, lambda: white.tinted((256, 0, 0)))
raises("negative component", ValueError, lambda: white.tinted((0, -1, 0)))
raises("missing colour", TypeError, lambda: white.tinted())
# tinted(value) raises exactly what Color(value) raises (PyColor::to_color, #450).
for bad in [(256, 0, 0), (0.5, 0.5, 0.5), (1, 2), "not-a-colour", None, 7, [1, 2, 3, 4, 5]]:
    try:
        mcrfpy.Color(bad)
        want = None
    except Exception as e:
        want = (type(e), str(e))
    try:
        white.tinted(bad)
        got = None
    except Exception as e:
        got = (type(e), str(e))
    check(f"tinted({bad!r}) raises what Color({bad!r}) raises", want is not None and got == want,
          f"Color: {want}, tinted: {got}")

print("\n=== font atlases ===")
atlas = mcrfpy.Texture.from_font(mcrfpy.default_font, 12, codepoints="AB")
tinted_atlas = atlas.tinted((255, 0, 0))
check("tinted() keeps a font atlas's tile tables",
      tinted_atlas.index("B") == atlas.index("B") and tinted_atlas.white_tile == atlas.white_tile)
check("copy() keeps a font atlas's tile tables", atlas.copy().index("A") == atlas.index("A"))

# ---- a texture with no CPU source: a snapshot ----
print("\n=== snapshot textures ===")
frame = mcrfpy.Frame(pos=(0, 0), size=(4, 2), fill_color=(0, 0, 255, 255), outline=0)
frame.children.append(mcrfpy.Frame(pos=(0, 0), size=(4, 1), fill_color=(255, 0, 0, 255), outline=0))
snap = mcrfpy.Sprite(snapshot=frame).texture
spx = snap.pixels()
check("snapshot pixels are top-to-bottom",
      spx == bytes([255, 0, 0, 255] * 4 + [0, 0, 255, 255] * 4), f"got {list(spx)}")
check("snapshot copy()/tinted()", snap.copy().pixels() == spx
      and snap.tinted((255, 255, 255, 255)).pixels() == spx)

print()
if errors:
    print(f"FAILED: {len(errors)}")
    for e in errors:
        print("  " + e)
    sys.exit(1)
print("PASS")
sys.exit(0)
