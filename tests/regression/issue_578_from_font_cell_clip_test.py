"""#578: Texture.from_font's default cell clipped common glyphs ('_', descenders, wide letters).

The default cell is now (ascent + descent) tall by ceil(unhinted advance) wide, so nothing in an
ordinary monospace font's ASCII range is clipped; box-drawing and block elements are stretched to
the cell, so stacked or side-by-side tiles join with no gap (TerminalLayer draws with these
textures).

Before the fix (DejaVu Sans Mono): 13 px clipped `_ g j p q y` (cell 8x15, line height < ascent +
descent); 14 px clipped `# % & @ A K R T W X Y _ k w` (cell 8 wide: the hinted advance, rounded
down); a 9x19 cell at 15 px left gaps between stacked U+2502.

Pixels are read from a screenshot of a TileLayer drawn 1:1 over black: a glyph pixel's red channel
rises with its alpha, a transparent pixel is 0.
"""
import os
import struct
import sys
import zlib

import mcrfpy
from mcrfpy import automation

errors = []


def test(name, cond, msg=""):
    if cond:
        print(f"  PASS: {name}")
    else:
        errors.append(f"{name} {msg}")
        print(f"  FAIL: {name} {msg}")


def read_png(path, crop_w, crop_h):
    """Red channel of the top-left crop_w x crop_h pixels of a PNG."""
    d = open(path, "rb").read()
    p, idat = 8, b""
    while p < len(d):
        n, = struct.unpack(">I", d[p:p + 4])
        typ, body = d[p + 4:p + 8], d[p + 8:p + 8 + n]
        p += 12 + n
        if typ == b"IHDR":
            w, h, _bd, ct = struct.unpack(">IIBB", body[:10])
        elif typ == b"IDAT":
            idat += body
    bpp = {2: 3, 6: 4}[ct]
    raw, full_stride, q = zlib.decompress(idat), w * bpp, 0
    stride = min(w, crop_w) * bpp
    rows, prev = [], bytearray(stride)
    for _ in range(min(h, crop_h)):
        ft, line = raw[q], bytearray(raw[q + 1:q + 1 + stride])
        q += 1 + full_stride
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if ft == 1: line[i] = (line[i] + a) & 255
            elif ft == 2: line[i] = (line[i] + b) & 255
            elif ft == 3: line[i] = (line[i] + ((a + b) >> 1)) & 255
            elif ft == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else (b if pb <= pc else c))) & 255
        rows.append(line)
        prev = line
    return [[row[x * bpp] for x in range(min(w, crop_w))] for row in rows]


_shot = [0]


def render(tex, tiles, cols, rows):
    """Draw {(cx, cy): tile}; returns the red channel of the cols x rows cell area, pixel rows."""
    cw, ch = tex.sprite_width, tex.sprite_height
    scene = mcrfpy.Scene(f"s578_{_shot[0]}")
    bg = mcrfpy.ColorLayer(z_index=-2, name="bg")
    tl = mcrfpy.TileLayer(z_index=-1, name="t", texture=tex)
    g = mcrfpy.Grid(grid_size=(cols, rows), pos=(0, 0), size=(cols * cw, rows * ch),
                    center_x=cols * cw / 2, center_y=rows * ch / 2, texture=tex, layers=[bg, tl])
    bg.fill(mcrfpy.Color(0, 0, 0))
    tl.fill(-1)
    for pos, idx in tiles.items():
        tl.set(pos, idx)
    scene.children.append(g)
    mcrfpy.current_scene = scene
    mcrfpy.step(0.1)
    path = f"test_578_{_shot[0]}.png"
    _shot[0] += 1
    automation.screenshot(path)
    px = read_png(path, cols * cw, rows * ch)
    os.remove(path)
    return px


def cell_pixels(px, tex, cx, cy):
    cw, ch = tex.sprite_width, tex.sprite_height
    return [px[cy * ch + y][cx * cw:(cx + 1) * cw] for y in range(ch)]


def ink(cell):
    return sum(v for row in cell for v in row)


DEJAVU = mcrfpy.Font("../tests/assets/fonts/DejaVuSansMono.ttf")  # vendored: fails, not skips, if absent
ASCII = [(0x20, 0x7E)]


def show(cps):
    return "".join(chr(c) for c in cps)


# --- no ASCII glyph is clipped by the default cell ----------------------------------------
print("=== DejaVu Sans Mono 12-20 px, ASCII: nothing clipped ===")
for px in range(12, 21):
    t = mcrfpy.Texture.from_font(DEJAVU, px, codepoints=ASCII)
    asc, desc, _lh = DEJAVU.metrics(px)
    test(f"{px} px: clipped is empty (cell {t.sprite_width}x{t.sprite_height})", t.clipped == [],
         f"clipped {show(t.clipped)!r}")
    test(f"{px} px: cell is ascent + descent tall", t.sprite_height == int(-(-asc // 1)) + int(-(-desc // 1)),
         f"{t.sprite_height} vs {asc}+{desc}")

# A second face with other outlines and metrics. This used to be the host's Liberation Mono,
# checked only where installed; a tracked font cannot be missing (#717). Bold, not Oblique:
# a slanted face's A, W and X do overhang the advance at some sizes, and `clipped` says so.
for face in ("DejaVuSansMono-Bold",):
    print(f"=== {face} 12-20 px, ASCII: nothing clipped ===")
    other = mcrfpy.Font(f"../tests/assets/fonts/{face}.ttf")
    for px in range(12, 21):
        t = mcrfpy.Texture.from_font(other, px, codepoints=ASCII)
        test(f"{face} {px} px: clipped is empty", t.clipped == [], f"clipped {show(t.clipped)!r}")

# --- the pixels: each glyph in the default cell has all the ink it has in a roomy cell -----
print("=== glyphs keep their ink ===")
SAMPLE = "gyjpq_|#&@AKRTWXYkw"
for px in (13, 14, 15, 17):
    t = mcrfpy.Texture.from_font(DEJAVU, px, codepoints=SAMPLE)
    roomy = mcrfpy.Texture.from_font(DEJAVU, px, codepoints=SAMPLE, cell=(3 * px, 3 * px))
    test(f"{px} px: a roomy cell clips nothing either", roomy.clipped == [], f"{show(roomy.clipped)}")
    tiles = {(i, 0): t.index(c) for i, c in enumerate(SAMPLE)}
    rtiles = {(i, 0): roomy.index(c) for i, c in enumerate(SAMPLE)}
    a = render(t, tiles, len(SAMPLE), 1)
    b = render(roomy, rtiles, len(SAMPLE), 1)
    lost = []
    for i, c in enumerate(SAMPLE):
        ia, ib = ink(cell_pixels(a, t, i, 0)), ink(cell_pixels(b, roomy, i, 0))
        # faint antialiasing fringe may be cropped; anything worth a quarter of a pixel is not
        if ib - ia > 64:
            lost.append(f"{c}:{ia}/{ib}")
    test(f"{px} px: no glyph of {SAMPLE!r} loses ink in the default cell", not lost, f"{lost}")

# '_' reaches into the descent at 13 px: its row is drawn, inside the cell
t13 = mcrfpy.Texture.from_font(DEJAVU, 13, codepoints="_")
u = cell_pixels(render(t13, {(0, 0): t13.index("_")}, 1, 1), t13, 0, 0)
under_rows = [y for y, row in enumerate(u) if max(row) > 128]
test("13 px '_' is drawn below the baseline", under_rows and min(under_rows) >= t13.ascent,
     f"rows {under_rows}, ascent {t13.ascent}, cell h {t13.sprite_height}")

# --- box drawing and blocks tile with no gap ----------------------------------------------
print("=== box drawing tiles seamlessly ===")
BOX = [(0x2500, 0x259F)]
for label, kw in (("default cell at 15 px", {}), ("9x19 cell at 15 px", {"cell": (9, 19)}),
                  ("default cell at 13 px", {"size": 13}), ("12x30 cell at 16 px", {"cell": (12, 30), "size": 16})):
    size = kw.pop("size", 15)
    t = mcrfpy.Texture.from_font(DEJAVU, size, codepoints=BOX, **kw)
    cw, ch = t.sprite_width, t.sprite_height
    # three stacked U+2502: every pixel row of the strip is the same, and not empty
    px = render(t, {(0, y): t.index(0x2502) for y in range(3)}, 1, 3)
    strip = [px[y][:cw] for y in range(3 * ch)]
    test(f"{label}: stacked U+2502 has no gap or seam",
         max(strip[0]) > 128 and all(r == strip[0] for r in strip), f"rows {sorted(set(map(tuple, strip)))}")
    # three U+2500 side by side: every pixel column is the same, and not empty
    px = render(t, {(x, 0): t.index(0x2500) for x in range(3)}, 3, 1)
    cols = [tuple(px[y][x] for y in range(ch)) for x in range(3 * cw)]
    test(f"{label}: U+2500 side by side has no gap or seam",
         max(cols[0]) > 128 and all(c == cols[0] for c in cols), f"columns {sorted(set(cols))}")
    # a 2x2 of U+253C: the vertical stroke runs top to bottom, the horizontal one edge to edge
    px = render(t, {(x, y): t.index(0x253C) for x in range(2) for y in range(2)}, 2, 2)
    test(f"{label}: U+253C reaches all four cell edges",
         max(px[0][:cw]) > 128 and max(px[2 * ch - 1][:cw]) > 128 and
         max(r[0] for r in px[:ch]) > 128 and max(r[2 * cw - 1] for r in px[:ch]) > 128)
    # U+2588 full block fills the cell
    px = render(t, {(0, 0): t.index(0x2588)}, 1, 1)
    test(f"{label}: U+2588 fills every pixel of the cell", all(v == 255 for row in px for v in row),
         f"min {min(v for row in px for v in row)}")
    # U+2580 upper half block: the top row is full, the bottom row empty
    px = render(t, {(0, 0): t.index(0x2580)}, 1, 1)
    test(f"{label}: U+2580 is the upper half", min(px[0]) == 255 and max(px[ch - 1]) == 0)
    test(f"{label}: box glyphs are not reported as clipped", t.clipped == [], f"{[hex(c) for c in t.clipped]}")

# --- real overflow is still reported ------------------------------------------------------
print("=== overflow still reported ===")
small = mcrfpy.Texture.from_font(DEJAVU, 16, codepoints="gW", cell=(6, 10))
test("a cell too small for g and W lists both", small.clipped == [ord("W"), ord("g")], f"{small.clipped}")

if errors:
    print(f"FAIL: {len(errors)} check(s) failed")
    for e in errors:
        print("   ", e)
    sys.exit(1)
print("PASS")
sys.exit(0)
