"""#820: an aligned Caption is placed by its font's line box, and every size change realigns.

1. Line box, not glyph box. Alignment places a Caption's line box: horizontally its advance
   width from pos.x, vertically from the first line's top (ascent above the first baseline) to
   the last line's bottom (descent below the last baseline), from the font's metrics at its size
   (#478). So captions of one font and size aligned to one edge share a baseline whatever their
   letters ("ace" has no ascender or descender, "Tg" both, "xyz" a descender), multi-line too,
   and the caption's `baseline` setting does not move an aligned caption.

   Pixel check: a reference row of the same captions, NOT aligned, drawn with baseline=BASELINE
   at one y (a shared baseline by construction), then the aligned row: every caption's ink must
   be the reference ink moved by one common vertical offset.

2. Realign on every size change, and only for an aligned drawable: Caption text / font_size /
   outline / baseline (setters and animate()), Sprite scale / scale_x / scale_y / texture /
   sprite_index (setters and animate()), Frame / Grid w / h / size / resize() (and animate()),
   (sprite_index alone never changes a Sprite's size: a texture's cells are one size),
   Circle radius / outline, Arc radius / thickness, Line thickness. After each change the box is
   checked against the parent edge; the same change on a non-aligned drawable does not move it.

Run with a display.
"""
import os
import sys
import tempfile

import mcrfpy
from mcrfpy import automation

from _png import read_png

A = mcrfpy.Alignment
BG = (0, 0, 0)
PW, PH = 600, 200
MARGIN = 12
SHOT = os.path.join(tempfile.mkdtemp(prefix="mcrf820-"), "shot.png")
TEXTS = ["ace", "Tg", "xyz"]
COLS = [(10, 1), (210, 2), (410, 3)]        # (x, colour id) per caption
COLOURS = {1: (255, 0, 0), 2: (0, 255, 0), 3: (0, 0, 255)}

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)
    return cond


def close(a, b, tol=1e-3):
    return abs(a - b) <= tol


scene = mcrfpy.Scene("issue_820")
mcrfpy.current_scene = scene


def clear_scene():
    while len(scene.children):
        scene.children.remove(scene.children[0])
    scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=BG))


def new_parent():
    p = mcrfpy.Frame(pos=(0, 0), size=(PW, PH), fill_color=(0, 0, 0, 0))
    scene.children.append(p)
    return p


def line_box(c):
    """The line box in parent coordinates (origin (0, 0), no rotation), from the public metrics."""
    n = c.text.count("\n") + 1
    top = c.baseline_y - c.ascent
    return (c.x, top, c.advance, c.ascent + c.descent + (n - 1) * c.line_height)


def ink_by_colour():
    """{colour id: (x0, y0, x1, y1)} of the pixels whose dominant channel is that colour."""
    automation.screenshot(SHOT)
    w, h, ch, px = read_png(SHOT, PW, PH)
    px = bytes(px)
    boxes = {}
    for y in range(h):
        row = px[y * w * ch:(y + 1) * w * ch]
        if not any(row):
            continue
        for x in range(w):
            r, g, b = row[x * ch:x * ch + 3]
            if max(r, g, b) < 128:
                continue
            cid = 1 if r >= 128 else (2 if g >= 128 else 3)
            x0, y0, x1, y1 = boxes.get(cid, (x, y, x + 1, y + 1))
            boxes[cid] = (min(x0, x), min(y0, y), max(x1, x + 1), max(y1, y + 1))
    return boxes


def make_caption(text, cid, **kw):
    return mcrfpy.Caption(text=text, font_size=32, fill_color=COLOURS[cid], **kw)


# ---------------------------------------------------------------------------------------------
print("1. a row of aligned captions shares a baseline (pixels)")


def reference_row(texts, y):
    clear_scene()
    p = new_parent()
    for text, (x, cid) in zip(texts, COLS):
        p.children.append(make_caption(text, cid, pos=(x, y), baseline=mcrfpy.TextBaseline.BASELINE))
    return ink_by_colour()


def aligned_row(texts, mode, baseline):
    clear_scene()
    p = new_parent()
    caps = []
    for text, (x, cid) in zip(texts, COLS):
        c = make_caption(text, cid, baseline=getattr(mcrfpy.TextBaseline, baseline))
        c.align = mode
        c.horiz_margin = x
        if mode != A.CENTER_LEFT:
            c.vert_margin = MARGIN
        else:
            # Centring puts the box at (h_parent - h) / 2: keep that a whole pixel, so the pixel
            # comparison is not about how glyphs sample at a half-pixel offset. The numbers below
            # check the centring itself.
            h = line_box(c)[3]
            p.h = PH + (round(PH - h) % 2)
        p.children.append(c)
        caps.append(c)
    return ink_by_colour(), caps, p.h


for texts in (TEXTS, ["ace\nTg", "Tg\nxyz", "xyz\nace"]):
    ref = reference_row(texts, 100)
    check(len(ref) == 3, f"{texts}: reference row drew {sorted(ref)}")
    for mode in (A.TOP_LEFT, A.CENTER_LEFT, A.BOTTOM_LEFT):
        for baseline in ("TOP", "BASELINE", "EM_TOP"):
            tag = f"{texts!r} {mode.name} baseline={baseline}"
            got, caps, ph = aligned_row(texts, mode, baseline)
            if not check(sorted(got) == [1, 2, 3], f"{tag}: drew {sorted(got)}"):
                continue
            dys = {cid: got[cid][1] - ref[cid][1] for cid in got}
            dys_bottom = {cid: got[cid][3] - ref[cid][3] for cid in got}
            check(len(set(dys.values())) == 1 and dys == dys_bottom,
                  f"{tag}: inks not one common shift from a shared baseline: top dy {dys}, bottom dy {dys_bottom}")
            for cid in got:
                check(got[cid][0] == ref[cid][0] and got[cid][2] == ref[cid][2],
                      f"{tag}: caption {cid} moved horizontally: {got[cid]} vs {ref[cid]}")
            # The numbers: the line box sits at the edge, and the first baselines agree
            ys = [c.baseline_y for c in caps]
            check(max(ys) - min(ys) < 1e-3, f"{tag}: baseline_y differ {ys}")
            for c in caps:
                x, top, w, h = line_box(c)
                want_top = {A.TOP_LEFT: MARGIN, A.CENTER_LEFT: (ph - h) / 2,
                            A.BOTTOM_LEFT: ph - h - MARGIN}[mode]
                check(close(top, want_top), f"{tag} {c.text!r}: line box top {top} != {want_top}")


# ---------------------------------------------------------------------------------------------
print("2. every size change realigns an aligned drawable, and only an aligned one")


def frame_parent():
    clear_scene()
    return new_parent()


def caption_at_edge(c):
    """BOTTOM_RIGHT: the line box's right and bottom edges are MARGIN inside the parent."""
    x, top, w, h = line_box(c)
    return close(x + w, PW - MARGIN, 1e-2) and close(top + h, PH - MARGIN, 1e-2), (x, top, w, h)


def box_at_edge(d):
    (bx, by), (bw, bh) = d.bounds
    return close(bx + bw, PW - MARGIN, 1e-2) and close(by + bh, PH - MARGIN, 1e-2), d.bounds


def run_anim(d, prop, value):
    d.animate(prop, value, 0.05)
    for _ in range(10):
        mcrfpy.step(0.02)


TEX16 = mcrfpy.Texture.from_bytes(bytes([255, 255, 255, 255]) * (16 * 16), 16, 16, 16, 16, "<w16>")
TEX40 = mcrfpy.Texture.from_bytes(bytes([255, 255, 255, 255]) * (40 * 24), 40, 24, 40, 24, "<w40x24>")
TEXSHEET = mcrfpy.Texture.from_bytes(bytes([255, 255, 255, 255]) * (40 * 12), 40, 12, 20, 12, "<sheet20x12>")

CAPTION_CHANGES = [
    ("text", lambda c: setattr(c, "text", "Tgyjq longer")),
    ("text multi-line", lambda c: setattr(c, "text", "two\nlines")),
    ("font_size", lambda c: setattr(c, "font_size", 48)),
    ("outline", lambda c: setattr(c, "outline", 3)),
    ("baseline", lambda c: setattr(c, "baseline", mcrfpy.TextBaseline.BASELINE)),
    ("animate font_size", lambda c: run_anim(c, "font_size", 20.0)),
    ("animate outline", lambda c: run_anim(c, "outline", 4.0)),
]

for name, change in CAPTION_CHANGES:
    p = frame_parent()
    c = make_caption("ace", 1)
    c.align = A.BOTTOM_RIGHT
    c.margin = MARGIN
    p.children.append(c)
    ok, box = caption_at_edge(c)
    check(ok, f"Caption before {name}: line box {box} not at the BOTTOM_RIGHT edge")
    change(c)
    ok, box = caption_at_edge(c)
    check(ok, f"Caption after {name}: line box {box} not at the BOTTOM_RIGHT edge")

    p = frame_parent()
    c = make_caption("ace", 1, pos=(33, 44))
    p.children.append(c)
    change(c)
    check((c.x, c.y) == (33, 44), f"non-aligned Caption moved by {name}: pos {(c.x, c.y)}")


def make_sprite():
    return mcrfpy.Sprite(texture=TEX16, sprite_index=0)


SPRITE_CHANGES = [
    ("scale", lambda s: setattr(s, "scale", 3.0)),
    ("scale_x", lambda s: setattr(s, "scale_x", 2.5)),
    ("scale_y", lambda s: setattr(s, "scale_y", 0.5)),
    ("texture", lambda s: setattr(s, "texture", TEX40)),
    ("texture, then sprite_index", lambda s: (setattr(s, "texture", TEXSHEET), setattr(s, "sprite_index", 1))),
    ("animate scale", lambda s: run_anim(s, "scale", 4.0)),
    ("animate scale_x", lambda s: run_anim(s, "scale_x", 3.0)),
]

FRAME_CHANGES = [
    ("w", lambda f: setattr(f, "w", 90)),
    ("h", lambda f: setattr(f, "h", 70)),
    ("size", lambda f: setattr(f, "size", (120, 30))),
    ("resize()", lambda f: f.resize(75, 55)),
    ("animate w", lambda f: run_anim(f, "w", 140.0)),
    ("animate size", lambda f: run_anim(f, "size", (50.0, 80.0))),
]

SHAPES = [
    ("Sprite", make_sprite, SPRITE_CHANGES),
    ("Frame", lambda: mcrfpy.Frame(size=(40, 30)), FRAME_CHANGES),
    ("Grid", lambda: mcrfpy.Grid(grid_size=(4, 3), size=(64, 48), texture=mcrfpy.default_texture),
     FRAME_CHANGES[:4]),
    ("Circle", lambda: mcrfpy.Circle(radius=10), [
        ("radius", lambda d: setattr(d, "radius", 25)),
        ("outline", lambda d: setattr(d, "outline", 6)),
        ("animate radius", lambda d: run_anim(d, "radius", 30.0))]),
    ("Arc", lambda: mcrfpy.Arc(radius=20, start_angle=0, end_angle=360, thickness=4), [
        ("radius", lambda d: setattr(d, "radius", 35)),
        ("thickness", lambda d: setattr(d, "thickness", 12)),
        ("animate radius", lambda d: run_anim(d, "radius", 10.0))]),
    ("Line", lambda: mcrfpy.Line(start=(0, 0), end=(60, 20), thickness=4), [
        ("thickness", lambda d: setattr(d, "thickness", 14)),
        ("animate thickness", lambda d: run_anim(d, "thickness", 9.0))]),
]

for kind, make, changes in SHAPES:
    for name, change in changes:
        p = frame_parent()
        d = make()
        d.align = A.BOTTOM_RIGHT
        d.margin = MARGIN
        p.children.append(d)
        ok, box = box_at_edge(d)
        check(ok, f"{kind} before {name}: bounds {box} not at the BOTTOM_RIGHT edge")
        before = d.bounds
        change(d)
        check(d.bounds[1] != before[1], f"{kind} {name}: the change did not change the size (test is vacuous)")
        ok, box = box_at_edge(d)
        check(ok, f"{kind} after {name}: bounds {box} not at the BOTTOM_RIGHT edge")

        p = frame_parent()
        d = make()
        p.children.append(d)
        d.pos = (33, 44)
        change(d)
        check((d.x, d.y) == (33, 44), f"non-aligned {kind} moved by {name}: pos {(d.x, d.y)}")


print("3. an aligned Frame that is resized realigns itself and its aligned children")
p = frame_parent()
f = mcrfpy.Frame(size=(100, 60), align=A.BOTTOM_RIGHT, margin=MARGIN)
p.children.append(f)
inner = make_caption("Tg", 2, align=A.BOTTOM_RIGHT, margin=4)
f.children.append(inner)
f.w = 160
ok, box = box_at_edge(f)
check(ok, f"Frame after w: bounds {box} not at the edge")
x, top, w, h = line_box(inner)
check(close(x + w, 160 - 4, 1e-2) and close(top + h, 60 - 4, 1e-2),
      f"child caption's line box {(x, top, w, h)} not at its resized parent's edge")


if failures:
    print(f"FAIL: {len(failures)} failure(s)")
    for f_ in failures:
        print("  -", f_)
    sys.exit(1)
print("PASS")
sys.exit(0)
