"""#692 verification: bounds, click_at and draw agree when the drawable is a child of a turned parent.

tests/regression/issue_692_bounds_hit_draw_test.py covers scene children and children of an
offset (unturned) Frame, per type x rotation x origin. issue_812_global_bounds_test.py covers
global_bounds through turned parents against pixels; issue_812_hit_test.py covers hits through
turned parents, but at the child's centre only. What was not pinned: the hit SHAPE (edge accuracy)
of a leaf under a turned/origin-bearing parent, against the pixels, and the three claims of #692
together there. This test does that.

For Frame, Sprite (scale 1 and 3), Circle, Arc, Line, GridView and Caption, as the child of a
Frame turned 35 degrees about a non-zero origin (and, nested, of one turned -60 inside it), with
the leaf itself unturned / turned 20 about an origin:

  * global_bounds is the box of the drawn pixels (1.5 px; Caption: pixels inside it);
  * a click at every lattice point whose four neighbouring pixels are drawn hits; a click at
    every point with nothing drawn within 2 px misses (Caption: hits are inside global_bounds).

Alignment of a Caption is not tested here (#820).

Run with a display.
"""
import os
import sys
import tempfile

import mcrfpy
from mcrfpy import automation

from _png import read_png

BG = (0, 0, 0)
COL = (255, 0, 255)
CROP_W, CROP_H = 640, 560
SHOT = os.path.join(tempfile.mkdtemp(prefix="mcrf692v-"), "shot.png")
TEX = mcrfpy.Texture.from_bytes(bytes(list(COL) + [255]) * (24 * 16), 24, 16, 24, 16, "<solid692v>")

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)
        print("  FAIL: " + msg)
    return cond


scene = mcrfpy.Scene("issue_692_verify")
mcrfpy.current_scene = scene


def clear_scene():
    while len(scene.children):
        scene.children.remove(scene.children[0])
    scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=BG))


def sprite(scale):
    def make():
        s = mcrfpy.Sprite(pos=(60, 40), texture=TEX, sprite_index=0)
        s.scale = scale
        return s
    return make


KINDS = [
    ("Frame", lambda: mcrfpy.Frame(pos=(50, 30), size=(70, 30), fill_color=COL, outline=0), False),
    ("Sprite@1", sprite(1.0), False),
    ("Sprite@3", sprite(3.0), False),
    ("Circle", lambda: mcrfpy.Circle(center=(80, 50), radius=24, fill_color=COL), False),
    ("Arc", lambda: mcrfpy.Arc(center=(80, 50), radius=28, start_angle=-30, end_angle=150,
                               thickness=10, color=COL), False),
    ("Line", lambda: mcrfpy.Line(start=(40, 30), end=(120, 60), thickness=8, color=COL), False),
    ("GridView", lambda: mcrfpy.Grid(grid_size=(4, 2), pos=(50, 30), size=(64, 32),
                                     texture=mcrfpy.default_texture, fill_color=COL), False),
    ("Caption", lambda: _caption(), True),
]


def _caption():
    c = mcrfpy.Caption(pos=(40, 20), text="HgHg", fill_color=COL)
    c.font_size = 28
    return c


def holder(pos, size, origin, rotation):
    f = mcrfpy.Frame(pos=pos, size=size, fill_color=(0, 0, 0, 0))
    f.origin = origin
    f.rotation = rotation
    return f


def drawn_pixels(text_like):
    automation.screenshot(SHOT)
    w, h, ch, px = read_png(SHOT, CROP_W, CROP_H)
    out = set()
    for y in range(h):
        for x in range(w):
            i = (y * w + x) * ch
            rgb = (px[i], px[i + 1], px[i + 2])
            if (rgb != BG) if text_like else (rgb == COL):
                out.add((x, y))
    return out


def clicked(hits, pt):
    hits.clear()
    automation.mouseDown(pt)
    automation.mouseUp(pt)
    return bool(hits)


def run(name, make, text_like, leaf_rot, leaf_origin, depth):
    tag = f"{name} leaf rot={leaf_rot:g} origin={leaf_origin} depth={depth}"
    clear_scene()
    leaf = make()
    leaf.origin = leaf_origin
    leaf.rotation = leaf_rot
    hits = []
    leaf.on_click = lambda pos, button, action: hits.append(action)
    outer = holder((320, 280), (200, 160), (100, 80), 35.0)
    scene.children.append(outer)
    if depth == 2:
        mid = holder((30, 20), (160, 120), (20, 10), -60.0)
        outer.children.append(mid)
        mid.children.append(leaf)
    else:
        outer.children.append(leaf)
    drawn = drawn_pixels(text_like)
    if not check(drawn, f"{tag}: nothing drawn"):
        return
    xs = [p[0] for p in drawn]
    ys = [p[1] for p in drawn]
    x0, y0, x1, y1 = min(xs), min(ys), max(xs) + 1, max(ys) + 1
    (bx, by), (bw, bh) = leaf.global_bounds
    bx, by, bw, bh = float(bx), float(by), float(bw), float(bh)
    tol = 1.5
    if text_like:
        check(x0 >= bx - 2 * tol and y0 >= by - 2 * tol and x1 <= bx + bw + 2 * tol and y1 <= by + bh + 2 * tol,
              f"{tag}: ink ({x0}, {y0}, {x1}, {y1}) outside global_bounds {(bx, by, bx + bw, by + bh)}")
    else:
        check(abs(x0 - bx) <= tol and abs(y0 - by) <= tol and abs(x1 - bx - bw) <= tol
              and abs(y1 - by - bh) <= tol,
              f"{tag}: global_bounds {(round(bx, 1), round(by, 1), round(bx + bw, 1), round(by + bh, 1))} "
              f"vs drawn {(x0, y0, x1, y1)}")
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
            elif all(q in drawn for q in quad):
                if not clicked(hits, (x, y)):
                    bad_miss.append((x, y))
            elif not any((x + dx, y + dy) in drawn for dx in range(-2, 2) for dy in range(-2, 2)):
                if clicked(hits, (x, y)):
                    bad_hit.append((x, y))
    check(not bad_miss, f"{tag}: {len(bad_miss)} drawn points miss, e.g. {bad_miss[:4]}")
    check(not bad_hit, f"{tag}: {len(bad_hit)} undrawn points hit, e.g. {bad_hit[:4]}")


for name, make, text_like in KINDS:
    for leaf_rot, leaf_origin in ((0.0, (0.0, 0.0)), (20.0, (12.0, 8.0))):
        for depth in (1, 2):
            run(name, make, text_like, leaf_rot, leaf_origin, depth)
    print(f"  {name}: done ({len(failures)} failure(s) so far)")

if failures:
    print(f"FAIL: {len(failures)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
