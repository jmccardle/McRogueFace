"""#692 (#730 step 2): one origin convention. Drawn pixels, click hits and `bounds` agree.

Every drawable has a local space (a box's (0, 0) is its top-left; a Circle's or Arc's centre, a
Line's midpoint), and, since the #692 follow-up restored 0.6.0's anchor convention,

    parent = pos + R(rotation) * S(scale) * (local - origin)

so `pos` is where the local point `origin` lands (origin in unscaled units: a Sprite's are
texture pixels; S is a Sprite's scale, 1 for every other type). render(), the click test, the
hover test and `bounds` all derive from that one transform.

For each type (Frame, Sprite at scale 1 and 3, Caption, Circle, Arc, Line, GridView; Sprite and
Caption also with a shader) x rotation {0, 30, 90} x origin {(0, 0), non-zero} x {scene child,
child of an offset Frame}, the scene is drawn (screenshot), then:

  * drawn pixels and click hits agree, to within 1 px of the drawn edge (Caption: every glyph
    pixel is a hit and every hit is inside `bounds`, since the hit shape is the ink box);
  * `global_bounds` is the box of the drawn pixels, to within 1 px;
  * with rotation 0, changing `origin` from (0, 0) moves the drawn pixels by exactly -S * origin;
  * the drawn pixels do not depend on whether the drawable is a scene child or sits at the
    same screen place inside an offset Frame.

Also (Review B1, N5): w / h / size read and write the unrotated size on a rotated Frame with
an origin; an aligned child stays put when its parent rotates about an origin; a Sprite's
bounds are right before its first draw; Viewport3D bounds and clicks (it has no rotation or
origin); an aligned Caption's glyph box is what alignment places, and origin or rotation
do not move it (#792).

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
CROP_W, CROP_H = 560, 470
ANCHOR = (280, 235)          # screen point each shape is placed at
PARENT_POS = (40, 30)        # the offset Frame for the "child of a Frame" cases
ROTATIONS = (0.0, 30.0, 90.0)
ORIGINS = ((0.0, 0.0), (20.0, 10.0))

PASSTHROUGH = """
void main() {
    mcrf_out = texture(mcrf_texture, mcrf_uv);
}
"""

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)
    return cond


scene = mcrfpy.Scene("issue_692")
mcrfpy.current_scene = scene
SHOT = os.path.join(tempfile.mkdtemp(prefix="mcrf692-"), "shot.png")

TEX = mcrfpy.Texture.from_bytes(bytes(list(COL) + [255]) * (24 * 16), 24, 16, 24, 16, "<solid24x16>")
SHADER = mcrfpy.Shader(PASSTHROUGH)


# --- factories: each builds the drawable with its `pos` at `p` (parent coordinates) ----------

def make_frame(p):
    return mcrfpy.Frame(pos=p, size=(60, 40), fill_color=COL)


def make_sprite(scale, shader=False):
    def make(p):
        s = mcrfpy.Sprite(pos=p, texture=TEX, sprite_index=0)
        s.scale = scale
        if shader:
            s.shader = SHADER
        return s
    return make


def make_caption(shader=False):
    def make(p):
        c = mcrfpy.Caption(pos=p, text="HgH", fill_color=COL)
        c.font_size = 32
        if shader:
            c.shader = SHADER
        return c
    return make


def make_circle(p):
    return mcrfpy.Circle(center=p, radius=25, fill_color=COL)


def make_arc(p):
    return mcrfpy.Arc(center=p, radius=30, start_angle=-20, end_angle=200, thickness=10, color=COL)


def make_line(p):
    return mcrfpy.Line(start=(p[0] - 35, p[1] - 12), end=(p[0] + 35, p[1] + 12), thickness=8, color=COL)


def make_grid(p):
    return mcrfpy.Grid(grid_size=(4, 3), pos=p, size=(64, 48), texture=mcrfpy.default_texture,
                       fill_color=COL)


TYPES = [
    ("Frame", make_frame, False),
    ("Sprite@1", make_sprite(1.0), False),
    ("Sprite@3", make_sprite(3.0), False),
    ("Sprite@3+shader", make_sprite(3.0, True), False),
    ("Caption", make_caption(), True),
    ("Caption+shader", make_caption(True), True),
    ("Circle", make_circle, False),
    ("Arc", make_arc, False),
    ("Line", make_line, False),
    ("GridView", make_grid, False),
]


SCALE = {"Sprite@3": 3, "Sprite@3+shader": 3}   # S in the formula; 1 for the rest


def clear_scene():
    while len(scene.children):
        scene.children.remove(scene.children[0])
    scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=BG))


def place(make, rotation, origin, nested):
    """Build one case; return (drawable, list of hits)."""
    clear_scene()
    if nested:
        parent = mcrfpy.Frame(pos=PARENT_POS, size=(CROP_W + 200, CROP_H + 200), fill_color=(0, 0, 0, 0))
        scene.children.append(parent)
        d = make((ANCHOR[0] - PARENT_POS[0], ANCHOR[1] - PARENT_POS[1]))
        parent.children.append(d)
    else:
        d = make(ANCHOR)
        scene.children.append(d)
    d.origin = origin
    d.rotation = rotation
    hits = []
    d.on_click = lambda pos, button, action: hits.append(action)
    return d, hits


def drawn_pixels(text_like):
    automation.screenshot(SHOT)
    w, h, ch, px = read_png(SHOT, CROP_W, CROP_H)
    drawn = set()
    for y in range(h):
        row = y * w * ch
        for x in range(w):
            i = row + x * ch
            rgb = (px[i], px[i + 1], px[i + 2])
            if (rgb != BG) if text_like else (rgb == COL):
                drawn.add((x, y))
    return drawn


def bbox(pixels):
    xs = [p[0] for p in pixels]
    ys = [p[1] for p in pixels]
    return min(xs), min(ys), max(xs) + 1, max(ys) + 1   # half-open, like a rect


def clicked(hits, pt):
    # mouseDown/mouseUp, not click(): click() sleeps 10 ms between the two
    hits.clear()
    automation.mouseDown(pt)
    automation.mouseUp(pt)
    return bool(hits)


def run_case(name, make, text_like, rotation, origin, nested):
    tag = f"{name} rot={rotation:g} origin={origin} {'in Frame' if nested else 'scene child'}"
    d, hits = place(make, rotation, origin, nested)
    drawn = drawn_pixels(text_like)
    if not check(drawn, f"{tag}: nothing drawn"):
        return drawn
    x0, y0, x1, y1 = bbox(drawn)
    (bx, by), (bw, bh) = d.global_bounds
    bx, by, bw, bh = float(bx), float(by), float(bw), float(bh)
    tol = 1.5
    if text_like:
        # The hit shape of text is its ink box; rotated, the glyphs do not reach its corners,
        # so the drawn pixels lie inside `bounds` (and touch it unrotated).
        tight = rotation == 0
        ok = (x0 >= bx - tol and y0 >= by - tol and x1 <= bx + bw + tol and y1 <= by + bh + tol)
        if tight:
            ok = ok and abs(x0 - bx) <= tol and abs(y0 - by) <= tol and abs(x1 - (bx + bw)) <= tol \
                and abs(y1 - (by + bh)) <= tol
    else:
        ok = (abs(x0 - bx) <= tol and abs(y0 - by) <= tol and abs(x1 - (bx + bw)) <= tol
              and abs(y1 - (by + bh)) <= tol)
    check(ok, f"{tag}: global_bounds ({bx:.1f}, {by:.1f}, {bx + bw:.1f}, {by + bh:.1f}) vs drawn box "
              f"({x0}, {y0}, {x1}, {y1})")
    if not nested:
        (lx, ly), (lw, lh) = d.bounds
        check(abs(lx - bx) < 0.01 and abs(ly - by) < 0.01 and abs(lw - bw) < 0.01 and abs(lh - bh) < 0.01,
              f"{tag}: unparented bounds {d.bounds} != global_bounds {d.global_bounds}")

    # Click at the corner shared by pixels (x-1..x, y-1..y): all four drawn -> must hit;
    # nothing drawn in the 4x4 block around it -> must miss; otherwise it is the 1 px edge band.
    bad_miss, bad_hit = [], []
    for y in range(max(2, y0 - 6), min(CROP_H - 2, y1 + 6), 3):
        for x in range(max(2, x0 - 6), min(CROP_W - 2, x1 + 6), 3):
            quad = [(x - 1, y - 1), (x, y - 1), (x - 1, y), (x, y)]
            if text_like:
                inside = bx - 1 <= x <= bx + bw + 1 and by - 1 <= y <= by + bh + 1
                hit = clicked(hits, (x, y))
                if all(q in drawn for q in quad) and not hit:
                    bad_miss.append((x, y))
                if hit and not inside:
                    bad_hit.append((x, y))
                continue
            if all(q in drawn for q in quad):
                if not clicked(hits, (x, y)):
                    bad_miss.append((x, y))
            elif not any((x + dx, y + dy) in drawn for dx in range(-2, 2) for dy in range(-2, 2)):
                if clicked(hits, (x, y)):
                    bad_hit.append((x, y))
    check(not bad_miss, f"{tag}: {len(bad_miss)} drawn points miss, e.g. {bad_miss[:4]}")
    check(not bad_hit, f"{tag}: {len(bad_hit)} undrawn points hit, e.g. {bad_hit[:4]}")
    return drawn


def shift(pixels, dx, dy):
    return {(x + dx, y + dy) for (x, y) in pixels}


print("1. per type x rotation x origin x parent: drawn == hit == bounds")
for name, make, text_like in TYPES:
    for rotation in ROTATIONS:
        results = {}
        for origin in ORIGINS:
            for nested in (False, True):
                results[(origin, nested)] = run_case(name, make, text_like, rotation, origin, nested)
        for origin in ORIGINS:
            check(results[(origin, False)] == results[(origin, True)],
                  f"{name} rot={rotation:g} origin={origin}: drawn pixels differ between a scene "
                  f"child and the same place inside an offset Frame")
        if rotation == 0:
            # #692 follow-up (anchor): origin moves the unrotated drawable by -S * origin.
            sc = SCALE.get(name, 1)
            dx, dy = -int(ORIGINS[1][0] * sc), -int(ORIGINS[1][1] * sc)
            check(shift(results[(ORIGINS[0], False)], dx, dy) == results[(ORIGINS[1], False)],
                  f"{name} rot=0: origin {ORIGINS[0]} -> {ORIGINS[1]} does not move the drawn pixels by "
                  f"exactly ({dx}, {dy})")
    print(f"   {name}: done ({len(failures)} failure(s) so far)")


print("2. B1: w / h / size are the unrotated size; aligned children stay put")
clear_scene()
f = mcrfpy.Frame(pos=(100, 100), size=(60, 40))
f.origin = (20, 10)
f.rotation = 30
scene.children.append(f)
check((f.w, f.h) == (60, 40), f"rotated Frame w/h {(f.w, f.h)} != (60, 40)")
f.h = 50
check((f.w, f.h) == (60, 50), f"rotated Frame after h=50: {(f.w, f.h)} != (60, 50)")
f.w = 70
check((f.w, f.h) == (70, 50), f"rotated Frame after w=70: {(f.w, f.h)} != (70, 50)")
f.size = (80, 30)
check((f.size.x, f.size.y) == (80, 30), f"rotated Frame size round trip: {f.size}")
check((f.x, f.y) == (100, 100), f"rotated Frame pos moved: {(f.x, f.y)}")

box = mcrfpy.Frame(pos=(300, 100), size=(100, 80))
kid = mcrfpy.Frame(size=(10, 10), align=mcrfpy.Alignment.CENTER)
box.children.append(kid)
scene.children.append(box)
before = (kid.x, kid.y)
box.origin = (50, 40)
box.rotation = 30
box.w = 100   # realigns children
check((kid.x, kid.y) == before == (45, 35),
      f"aligned child on a rotated Frame with an origin moved: {before} -> {(kid.x, kid.y)}")

print("3. N5: Sprite bounds before the first draw")
s = mcrfpy.Sprite(pos=(10, 20), texture=TEX, sprite_index=0)
s.scale = 2.0
s.origin = (12, 8)        # texture pixels: the centre of the 24x16 texture (48x32 drawn)
s.rotation = 90
(sx, sy), (sw, sh) = s.bounds
# the centre is placed at pos (10, 20) and turned a quarter: 32 wide, 48 tall, centred there
check(abs(sx + 6) < 0.01 and abs(sy + 4) < 0.01 and abs(sw - 32) < 0.01 and abs(sh - 48) < 0.01,
      f"Sprite bounds before any draw: {s.bounds} != ((-6, -4), (32, 48))")

print("4. Viewport3D: bounds = (pos, size), clicks inside it, scene child and in a Frame")
for nested in (False, True):
    clear_scene()
    vp = mcrfpy.Viewport3D(pos=(60, 50), size=(80, 60))
    if nested:
        holder = mcrfpy.Frame(pos=(100, 40), size=(400, 300), fill_color=(0, 0, 0, 0))
        holder.children.append(vp)
        scene.children.append(holder)
        gx, gy = 160, 90
    else:
        scene.children.append(vp)
        gx, gy = 60, 50
    (bx, by), (bw, bh) = vp.global_bounds
    check((bx, by, bw, bh) == (gx, gy, 80, 60), f"Viewport3D nested={nested} global_bounds {vp.global_bounds}")
    vhits = []
    vp.on_click = lambda pos, button, action: vhits.append(action)
    for pt, want in (((gx + 5, gy + 5), True), ((gx + 75, gy + 55), True),
                     ((gx - 3, gy + 5), False), ((gx + 83, gy + 5), False)):
        check(clicked(vhits, pt) == want, f"Viewport3D nested={nested}: click {pt} hit={bool(vhits)}, want {want}")

print("5. #692 item 3 / #792 / #820: an aligned Caption's line box sits where alignment says")
# Alignment places the font's line box (#820: the advance wide, from the line's top to its
# bottom), baseline shift included, not `pos` and not the ink `bounds`; an origin moves `pos` by
# +origin so the box stays put (#792), and rotation does not move `pos`.
clear_scene()
holder = mcrfpy.Frame(pos=(100, 100), size=(300, 120))
cap = mcrfpy.Caption(text="Centre me", align=mcrfpy.Alignment.CENTER)
cap.font_size = 24
holder.children.append(cap)
scene.children.append(holder)
line_top = cap.baseline_y - cap.ascent
line_h = cap.ascent + cap.descent
check(abs(cap.x + cap.advance / 2 - 150) < 1e-3 and abs(line_top + line_h / 2 - 60) < 1e-3,
      f"aligned Caption line box ({cap.x}, {line_top}, {cap.advance}, {line_h}) not centred in the 300x120 holder")
before = (cap.x, cap.y, tuple(cap.bounds[0]), tuple(cap.bounds[1]))
cap.origin = (10, 5)
holder.w = 300   # realigns children
after = (cap.x, cap.y, tuple(cap.bounds[0]), tuple(cap.bounds[1]))
want = (before[0] + 10, before[1] + 5, before[2], before[3])
check(after == want, f"aligned Caption with origin (10, 5): {before} -> {after}, want {want}")
cap.rotation = 45
holder.w = 300
check((cap.x, cap.y) == want[:2], f"aligned Caption pos moved when rotated: {want[:2]} -> {(cap.x, cap.y)}")

if failures:
    print(f"FAIL: {len(failures)} failure(s)")
    for msg in failures:
        print("  -", msg)
    sys.exit(1)
print("PASS")
sys.exit(0)
