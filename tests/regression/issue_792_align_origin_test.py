"""#792: alignment places the drawable's layout box, not its `pos`, so `origin` never moves it.

Under the anchor convention (#692)

    parent = pos + R(rotation) * S * (local - origin)

`pos` is where `origin` lands. Alignment used to compute `pos` from the layout box, so an aligned
drawable with an origin was drawn shifted by -S * origin from the place alignment chose. Now
alignment places the unrotated drawn box:

    pos = aligned_box_topleft + (pos - layout_box_topleft) + S * origin

(the middle term is a Circle's / Arc's centre, a Line's midpoint, a Caption's line-box offset:
#692 item 3 and #820, the Caption's line box -- its advance wide, from the first line's top to its
bottom, baseline shift included -- is what is aligned, and its ink is drawn at its fixed offset
from that box).

For every align mode x origin {(0, 0), the local centre, an odd point} x kind (Frame, Sprite
with scale 2, Caption, Circle, Arc, Line, GridView), inside a Frame:

  1. the drawn pixels' box is the aligned box (to 1.5 px), `pos` is the box's top-left plus
     S * origin (plus the kind's own offset), and a click on the drawn shape hits while a click
     just outside the box misses;
  2. origin (0, 0) gives exactly the pre-#792 `pos` (bit for bit), except a Caption, whose
     line box (not `pos`) now sits on the aligned spot;
  3. with rotation, the drawable turns about origin at the aligned place: `pos` does not move,
     and the drawn pixels are the rotated aligned box about pos;
  4. setting `origin` on an aligned drawable keeps its box where alignment says (it realigns);
     writing `pos` still moves it until the next realign; CENTER with a margin still raises.

Run with a display.
"""
import math
import os
import sys
import tempfile

import mcrfpy
from mcrfpy import automation

from _png import read_png

BG = (0, 0, 0)
COL = (255, 0, 255)
PARENT_POS = (40, 30)
PARENT_SIZE = (300, 220)
CROP_W, CROP_H = 400, 300
MARGIN = 10
SHOT = os.path.join(tempfile.mkdtemp(prefix="mcrf792-"), "shot.png")

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)
    return cond


scene = mcrfpy.Scene("issue_792")
mcrfpy.current_scene = scene
TEX = mcrfpy.Texture.from_bytes(bytes(list(COL) + [255]) * (24 * 16), 24, 16, 24, 16, "<solid24x16>")

A = mcrfpy.Alignment
MODES = [A.TOP_LEFT, A.TOP_CENTER, A.TOP_RIGHT, A.CENTER_LEFT, A.CENTER, A.CENTER_RIGHT,
         A.BOTTOM_LEFT, A.BOTTOM_CENTER, A.BOTTOM_RIGHT]


# Each kind: (name, factory, text_like, S, local box (left, top, w, h) in unscaled local units)
def make_frame():
    return mcrfpy.Frame(size=(60, 40), fill_color=COL)


def make_sprite():
    s = mcrfpy.Sprite(texture=TEX, sprite_index=0)
    s.scale = 2.0
    return s


def make_caption():
    c = mcrfpy.Caption(text="HgH", fill_color=COL)
    c.font_size = 32
    return c


def make_circle():
    return mcrfpy.Circle(radius=25, fill_color=COL)


def make_arc():
    return mcrfpy.Arc(radius=30, start_angle=0, end_angle=360, thickness=10, color=COL)


def make_line():
    return mcrfpy.Line(start=(0, 0), end=(70, 24), thickness=8, color=COL)


def make_grid():
    return mcrfpy.Grid(grid_size=(4, 3), size=(64, 48), texture=mcrfpy.default_texture, fill_color=COL)


KINDS = [
    ("Frame", make_frame, False, 1.0),
    ("Sprite@2", make_sprite, False, 2.0),
    ("Caption", make_caption, True, 1.0),
    ("Circle", make_circle, False, 1.0),
    ("Arc", make_arc, False, 1.0),
    ("Line", make_line, False, 1.0),
    ("GridView", make_grid, False, 1.0),
]


def local_box(d, s):
    """(left, top, w, h) of the drawable's local drawn box, unscaled: from its unrotated bounds
    with origin (0, 0), which are pos + S * local."""
    (bx, by), (bw, bh) = d.bounds
    return ((bx - d.x) / s, (by - d.y) / s, bw / s, bh / s)


def aligned_local_box(d, s, text_like):
    """(left, top, w, h) of the box alignment places, in local units: the drawn box, except a
    Caption's line box (#820), from its public metrics (origin (0, 0), one line)."""
    if not text_like:
        return local_box(d, s)
    return (0.0, d.baseline_y - d.ascent - d.y, d.advance, d.ascent + d.descent)


def origins_for(lb):
    left, top, w, h = lb
    return [(0.0, 0.0), (left + w / 2, top + h / 2), (7.0, -3.0)]


def aligned_tl(mode, cw, ch):
    pw, ph = PARENT_SIZE
    m = 0 if mode == A.CENTER else MARGIN
    col = {A.TOP_LEFT: 0, A.CENTER_LEFT: 0, A.BOTTOM_LEFT: 0,
           A.TOP_CENTER: 1, A.CENTER: 1, A.BOTTOM_CENTER: 1}.get(mode, 2)
    row = {A.TOP_LEFT: 0, A.TOP_CENTER: 0, A.TOP_RIGHT: 0,
           A.CENTER_LEFT: 1, A.CENTER: 1, A.CENTER_RIGHT: 1}.get(mode, 2)
    x = (m, (pw - cw) / 2.0, pw - cw - m)[col]
    y = (m, (ph - ch) / 2.0, ph - ch - m)[row]
    return x, y


def clear_scene():
    while len(scene.children):
        scene.children.remove(scene.children[0])
    scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=BG))


def build(make, mode, origin, rotation=0.0, origin_after=False):
    clear_scene()
    parent = mcrfpy.Frame(pos=PARENT_POS, size=PARENT_SIZE, fill_color=(0, 0, 0, 0))
    scene.children.append(parent)
    d = make()
    if not origin_after:
        d.origin = origin
    d.rotation = rotation
    d.align = mode
    if mode != A.CENTER:
        d.margin = MARGIN
    parent.children.append(d)      # alignment is applied here
    if origin_after:
        d.origin = origin
    hits = []
    d.on_click = lambda pos, button, action: hits.append(action)
    return d, hits


def drawn_pixels(text_like):
    """The set of (x, y) drawn in the crop: COL pixels, or (text) anything but BG.
    Scans row bytes with find / strip: a per-pixel Python loop costs more than the shot."""
    automation.screenshot(SHOT)
    w, h, ch, px = read_png(SHOT, CROP_W, CROP_H)
    px = bytes(px)
    drawn = set()
    pat = bytes(COL)
    stride = w * ch
    bg_row = bytes(BG + (255,) * (ch - 3)) * w
    for y in range(h):
        r = px[y * stride:(y + 1) * stride]
        if text_like:
            # the first and last bytes that differ from a background row (big-int XOR)
            diff = int.from_bytes(r, "big") ^ int.from_bytes(bg_row, "big")
            if not diff:
                continue
            first = len(r) - (diff.bit_length() + 7) // 8                 # byte index, from the left
            last = len(r) - 1 - ((diff & -diff).bit_length() - 1) // 8
            for x in range(first // ch, last // ch + 1):
                if tuple(r[x * ch:x * ch + 3]) != BG:
                    drawn.add((x, y))
        else:
            i = r.find(pat)
            while i != -1:
                if i % ch == 0:
                    drawn.add((i // ch, y))
                i = r.find(pat, i + 1)
    return drawn


def bbox(pixels):
    xs = [p[0] for p in pixels]
    ys = [p[1] for p in pixels]
    return min(xs), min(ys), max(xs) + 1, max(ys) + 1   # half-open


def clicked(hits, pt):
    hits.clear()
    automation.mouseDown(pt)
    automation.mouseUp(pt)
    return bool(hits)


def solid_point(drawn, box):
    """A drawn pixel corner with its 4x4 neighbourhood drawn, nearest the box centre."""
    x0, y0, x1, y1 = box
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    best = None
    for (x, y) in drawn:
        if all((x + dx, y + dy) in drawn for dx in range(-2, 2) for dy in range(-2, 2)):
            dist = (x - cx) ** 2 + (y - cy) ** 2
            if best is None or dist < best[0]:
                best = (dist, (x, y))
    return best and best[1]


def near(a, b, tol=1.5):
    return all(abs(p - q) <= tol for p, q in zip(a, b))


# Each kind's local box and the pre-#792 offset (pos - layout top-left) for origin (0, 0)
INFO = {}    # the aligned local box
INK = {}     # the drawn local box (the same but for a Caption: its ink)
for name, make, text_like, s in KINDS:
    d = make()
    INFO[name] = aligned_local_box(d, s, text_like)
    INK[name] = local_box(d, s)

print("1-2. every align mode x origin x kind: drawn box, pos, clicks")
for name, make, text_like, s in KINDS:
    lb = INFO[name]
    cw, ch = lb[2] * s, lb[3] * s
    for mode in MODES:
        for origin in origins_for(lb):
            tag = f"{name} {mode.name} origin={origin}"
            d, hits = build(make, mode, origin)
            tlx, tly = aligned_tl(mode, cw, ch)
            want_pos = (tlx - lb[0] * s + s * origin[0], tly - lb[1] * s + s * origin[1])
            check(abs(d.x - want_pos[0]) < 1e-3 and abs(d.y - want_pos[1]) < 1e-3,
                  f"{tag}: pos {(d.x, d.y)} != {want_pos}")
            drawn = drawn_pixels(text_like)
            if not check(drawn, f"{tag}: nothing drawn"):
                continue
            box = bbox(drawn)
            # the drawn box at its fixed offset from the aligned box (zero but for a Caption)
            ink = INK[name]
            ix, iy = tlx + (ink[0] - lb[0]) * s, tly + (ink[1] - lb[1]) * s
            want = (PARENT_POS[0] + ix, PARENT_POS[1] + iy,
                    PARENT_POS[0] + ix + ink[2] * s, PARENT_POS[1] + iy + ink[3] * s)
            check(near(box, want), f"{tag}: drawn box {box} != aligned box's drawn box {want}")
            pt = solid_point(drawn, box)
            if check(pt is not None, f"{tag}: no solid drawn point"):
                check(clicked(hits, pt), f"{tag}: click on the drawn shape at {pt} missed")
            mid_y = int((want[1] + want[3]) / 2)
            outside = (int(want[0]) - 4, mid_y)
            check(not clicked(hits, outside), f"{tag}: click outside the box at {outside} hit")
    print(f"   {name}: done ({len(failures)} failure(s) so far)")


# Exact pre-#792 values for origin (0, 0), recomputed independently of local_box()
print("2b. origin (0, 0): exactly the pre-#792 pos")
for name, make, text_like, s in KINDS:
    if name == "Caption":
        continue
    for mode in MODES:
        d, _ = build(make, mode, (0.0, 0.0))
        (bx, by), _ = d.bounds
        # pre-#792: the layout box's top-left landed on the aligned spot
        tlx, tly = aligned_tl(mode, d.bounds[1][0], d.bounds[1][1])
        check((bx, by) == (tlx, tly) or (abs(bx - tlx) < 1e-4 and abs(by - tly) < 1e-4),
              f"{name} {mode.name}: origin (0, 0) layout box at {(bx, by)} != {(tlx, tly)}")
        if name in ("Frame", "Sprite@2", "GridView"):
            check((d.x, d.y) == (tlx, tly), f"{name} {mode.name}: pos {(d.x, d.y)} != exactly {(tlx, tly)}")


print("2c. Caption: the line box (baseline shift included) is what is aligned (#820)")
for baseline in ("TOP", "BASELINE", "EM_TOP"):
    clear_scene()
    parent = mcrfpy.Frame(pos=PARENT_POS, size=PARENT_SIZE, fill_color=(0, 0, 0, 0))
    scene.children.append(parent)
    c = make_caption()
    c.baseline = getattr(mcrfpy.TextBaseline, baseline)
    c.align = A.BOTTOM_RIGHT
    c.margin = MARGIN
    parent.children.append(c)
    right, bottom = c.x + c.advance, c.baseline_y + c.descent
    check(abs(right - (PARENT_SIZE[0] - MARGIN)) < 1e-3 and abs(bottom - (PARENT_SIZE[1] - MARGIN)) < 1e-3,
          f"Caption baseline={baseline}: line box right/bottom {(right, bottom)} not at BOTTOM_RIGHT margin {MARGIN}")


print("3. rotation: the drawable turns about origin at the aligned place")
for name, make, text_like, s in KINDS:
    lb = INFO[name]
    cw, ch = lb[2] * s, lb[3] * s
    for mode in (A.TOP_LEFT, A.CENTER, A.BOTTOM_RIGHT):
        for origin in origins_for(lb)[1:]:
            tag = f"{name} {mode.name} origin={origin} rot=30"
            d0, _ = build(make, mode, origin)
            pos0 = (d0.x, d0.y)
            d, hits = build(make, mode, origin, rotation=30.0)
            check((d.x, d.y) == pos0, f"{tag}: pos {(d.x, d.y)} != unrotated {pos0}")
            tlx, tly = aligned_tl(mode, cw, ch)
            # the unrotated drawn box at its offset from the aligned box (a Caption's ink)
            ink = INK[name]
            tlx, tly = tlx + (ink[0] - lb[0]) * s, tly + (ink[1] - lb[1]) * s
            iw, ih = ink[2] * s, ink[3] * s
            ax, ay = PARENT_POS[0] + d.x, PARENT_POS[1] + d.y   # the anchor on screen
            c, sn = math.cos(math.radians(30)), math.sin(math.radians(30))
            pts = []
            for (px, py) in ((tlx, tly), (tlx + iw, tly), (tlx, tly + ih), (tlx + iw, tly + ih)):
                vx, vy = PARENT_POS[0] + px - ax, PARENT_POS[1] + py - ay
                pts.append((ax + c * vx - sn * vy, ay + sn * vx + c * vy))
            want = (min(p[0] for p in pts), min(p[1] for p in pts),
                    max(p[0] for p in pts), max(p[1] for p in pts))
            drawn = drawn_pixels(text_like)
            if not check(drawn, f"{tag}: nothing drawn"):
                continue
            box = bbox(drawn)
            if name in ("Circle", "Arc"):
                # a disc / ring does not change shape: only its centre turns about pos
                wc = ((want[0] + want[2]) / 2, (want[1] + want[3]) / 2)
                bc = ((box[0] + box[2]) / 2, (box[1] + box[3]) / 2)
                check(near(bc, wc), f"{tag}: drawn centre {bc} != turned centre {wc}")
            elif text_like or name == "Line":
                # glyphs and a line's quad do not reach the turned box's corners
                check(box[0] >= want[0] - 1.5 and box[1] >= want[1] - 1.5 and box[2] <= want[2] + 1.5
                      and box[3] <= want[3] + 1.5, f"{tag}: drawn box {box} outside turned box {want}")
            else:
                check(near(box, want), f"{tag}: drawn box {box} != turned box {want}")
            pt = solid_point(drawn, box)
            if check(pt is not None, f"{tag}: no solid drawn point"):
                check(clicked(hits, pt), f"{tag}: click on the drawn shape at {pt} missed")
    print(f"   {name}: done ({len(failures)} failure(s) so far)")


print("4. origin set after alignment; writing pos; CENTER + margin")
for name, make, text_like, s in KINDS:
    lb = INFO[name]
    origin = origins_for(lb)[2]
    d_before, _ = build(make, A.BOTTOM_RIGHT, origin)
    want = (d_before.x, d_before.y)
    d, _ = build(make, A.BOTTOM_RIGHT, origin, origin_after=True)
    check((d.x, d.y) == want, f"{name}: origin set after alignment: pos {(d.x, d.y)} != {want}")

clear_scene()
parent = mcrfpy.Frame(pos=PARENT_POS, size=PARENT_SIZE)
scene.children.append(parent)
f = mcrfpy.Frame(size=(60, 40), align=A.CENTER)
f.origin = (30, 20)
parent.children.append(f)
check((f.x, f.y) == (150, 110), f"CENTER Frame, origin at its centre: pos {(f.x, f.y)} != parent centre (150, 110)")
f.pos = (5, 5)
check((f.x, f.y) == (5, 5) and f.align == A.CENTER, f"writing pos: {(f.x, f.y)}, align {f.align}")
f.realign()
check((f.x, f.y) == (150, 110), f"realign after writing pos: {(f.x, f.y)}")
try:
    f.margin = 4
    check(False, "CENTER with a margin did not raise")
except ValueError:
    pass

if failures:
    print(f"FAIL: {len(failures)} failure(s)")
    for msg in failures[:int(os.environ.get("MCRF792_SHOW", "60"))]:
        print("  -", msg)
    sys.exit(1)
print("PASS")
sys.exit(0)
