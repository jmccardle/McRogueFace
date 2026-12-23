"""#692 follow-up: `origin` is the anchor again, as it was in 0.6.0 (SFML's convention).

    parent = pos + R(rotation) * S(scale) * (local - origin)

`pos` is where the local point `origin` lands; rotation and scale both turn and grow the
drawable about it. `origin` is in local, unscaled units (a Sprite's are texture pixels). With
origin (0, 0) nothing differs from a plain top-left placement. 0.7.0-preview.1 had made origin
only the rotation pivot, in drawn pixels, with pos always the top-left: games written for 0.6.0
drew their rotated objects in the wrong place. The cases are abstract versions of those objects:

1. A trailer on a hitch (a HUD panel): a Frame child turning about its kingpin.
2. A seesaw: a scaled Sprite plank turning about its fulcrum, animated between two tilts, as a
   scene child, a Frame child and a Grid child.
3. Growing about an anchor: an item that scales about its centre, a speech bubble that grows
   and wobbles about its bottom centre.
4. Frame, Caption, Circle, Arc, Line and GridView: unrotated, local `origin` sits at `pos`;
   rotated, it stays there; clicks match the drawn shape.

Run with a display.
"""
import math
import os
import sys
import tempfile

import mcrfpy
from mcrfpy import automation

from _png import read_png

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)
    return cond


def near(a, b, tol=0.01):
    return abs(float(a[0]) - b[0]) <= tol and abs(float(a[1]) - b[1]) <= tol


def rot(v, deg):
    r = math.radians(deg)
    c, s = math.cos(r), math.sin(r)
    return (c * v[0] - s * v[1], s * v[0] + c * v[1])


def anchor_map(pos, origin, deg, scale, local):
    """The convention under test, computed here independently of the engine."""
    d = ((local[0] - origin[0]) * scale, (local[1] - origin[1]) * scale)
    r = rot(d, deg)
    return (pos[0] + r[0], pos[1] + r[1])


def box_of(points):
    xs = [p[0] for p in points]
    ys = [p[1] for p in points]
    return min(xs), min(ys), max(xs) - min(xs), max(ys) - min(ys)


def bounds_tuple(b):
    (x, y), (w, h) = b
    return float(x), float(y), float(w), float(h)


def same_box(a, b, tol=0.01):
    return all(abs(p - q) <= tol for p, q in zip(a, b))


def clicked(hits, pt):
    hits.clear()
    automation.mouseDown((int(round(pt[0])), int(round(pt[1]))))
    automation.mouseUp((int(round(pt[0])), int(round(pt[1]))))
    return bool(hits)


SHOT = os.path.join(tempfile.mkdtemp(prefix="mcrf692a-"), "shot.png")
CROP_W, CROP_H = 700, 560
_shot = {}


def shoot():
    automation.screenshot(SHOT)
    w, h, ch, px = read_png(SHOT, CROP_W, CROP_H)
    _shot.update(w=w, ch=ch, px=px)


def pixel(pt):
    x, y = int(math.floor(pt[0])), int(math.floor(pt[1]))
    i = (y * _shot["w"] + x) * _shot["ch"]
    px = _shot["px"]
    return (px[i], px[i + 1], px[i + 2])


def solid(rgb, w, h, name):
    return mcrfpy.Texture.from_bytes(bytes(list(rgb) + [255]) * (w * h), w, h, w, h, name)


BG = (0, 0, 0)
scene = mcrfpy.Scene("issue_692_anchor")
mcrfpy.current_scene = scene


def clear_scene():
    while len(scene.children):
        scene.children.remove(scene.children[0])
    scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=BG))


# ---------------------------------------------------------------------------------------------
print("1. trailer on a hitch: a Frame child turning about its kingpin")
DARK = (20, 24, 32)
TRAILER = (230, 120, 40)
PANEL = (300, 200)
KINGPIN = (55, 44)            # in panel space
T_SIZE = (24, 92)
T_ORIGIN = (12, 6)
clear_scene()
panel = mcrfpy.Frame(pos=PANEL, size=(110, 150), fill_color=DARK)
trailer = mcrfpy.Frame(pos=KINGPIN, size=T_SIZE, fill_color=TRAILER)
trailer.origin = T_ORIGIN
panel.children.append(trailer)
scene.children.append(panel)
t_hits = []
trailer.on_click = lambda pos, button, action: t_hits.append(action)

check(same_box(bounds_tuple(trailer.bounds), (43, 38, 24, 92)),
      f"trailer at rotation 0: bounds {trailer.bounds} != ((43, 38), (24, 92)) in panel space")
check(same_box(bounds_tuple(trailer.global_bounds), (PANEL[0] + 43, PANEL[1] + 38, 24, 92)),
      f"trailer at rotation 0: global_bounds {trailer.global_bounds}")
check((trailer.x, trailer.y) == KINGPIN, f"trailer pos moved: {(trailer.x, trailer.y)}")

kp_screen = (PANEL[0] + KINGPIN[0], PANEL[1] + KINGPIN[1])
corners = [(0, 0), (T_SIZE[0], 0), (0, T_SIZE[1]), T_SIZE]
for deg in (0.0, 30.0, -30.0, 90.0):
    trailer.rotation = deg
    tag = f"trailer rot={deg:g}"
    check(near(trailer.to_global(T_ORIGIN), kp_screen, 0.01),
          f"{tag}: the kingpin is at {trailer.to_global(T_ORIGIN)}, not {kp_screen}")
    want = box_of([anchor_map(kp_screen, T_ORIGIN, deg, 1.0, c) for c in corners])
    check(same_box(bounds_tuple(trailer.global_bounds), want, 0.02),
          f"{tag}: global_bounds {bounds_tuple(trailer.global_bounds)} != rotated box {want}")
    # clicks: inside the rotated rectangle hits, just past its edges misses
    for local, want_hit in (((12, 80), True), ((3, 10), True), ((21, 88), True),
                            ((12, T_SIZE[1] + 3), False), ((-3, 46), False), ((T_SIZE[0] + 3, 46), False),
                            ((12, -3), False)):
        pt = anchor_map(kp_screen, T_ORIGIN, deg, 1.0, local)
        check(clicked(t_hits, pt) == want_hit,
              f"{tag}: click at local {local} (screen {pt[0]:.1f}, {pt[1]:.1f}) hit={bool(t_hits)}, want {want_hit}")
    # pixels: near the kingpin and at the far end
    shoot()
    for local in ((12, 12), (12, 86), (4, 50)):
        pt = anchor_map(kp_screen, T_ORIGIN, deg, 1.0, local)
        check(pixel(pt) == TRAILER, f"{tag}: pixel at local {local} (screen {pt}) is {pixel(pt)}, not the trailer")
    outside = anchor_map(kp_screen, T_ORIGIN, deg, 1.0, (12, -8))
    check(pixel(outside) == DARK, f"{tag}: pixel ahead of the kingpin {outside} is {pixel(outside)}, not the panel")


# ---------------------------------------------------------------------------------------------
print("2. seesaw: a scaled Sprite plank turning about its fulcrum")
PLANK = (200, 160, 90)
PW, PH = 48, 16
P_ORIGIN = (PW / 2.0, 9.0)    # texture pixels
TILT = 14.0
PLANK_TEX = solid(PLANK, PW, PH, "<plank48x16>")


def plank_cases():
    """(name, make) -> make() returns (sprite, screen point of its pos)."""
    def scene_child(scale):
        clear_scene()
        s = mcrfpy.Sprite(texture=PLANK_TEX, sprite_index=0)
        s.origin = P_ORIGIN
        s.scale = scale
        s.pos = (320, 260)
        scene.children.append(s)
        return s, (320, 260)

    def frame_child(scale):
        clear_scene()
        holder = mcrfpy.Frame(pos=(90, 70), size=(500, 400), fill_color=(0, 0, 0, 0))
        s = mcrfpy.Sprite(texture=PLANK_TEX, sprite_index=0)
        s.origin = P_ORIGIN
        s.scale = scale
        s.pos = (230, 190)
        holder.children.append(s)
        scene.children.append(holder)
        return s, (320, 260)

    def grid_child(scale):
        # The game's case: the plank is a Grid child, in world pixels (zoom 1, camera at rest:
        # world (0, 0) at the grid's top-left).
        clear_scene()
        g = mcrfpy.Grid(grid_size=(30, 20), pos=(40, 30), size=(480, 320), texture=mcrfpy.default_texture,
                        fill_color=(0, 0, 0, 255))
        s = mcrfpy.Sprite(texture=PLANK_TEX, sprite_index=0)
        s.origin = P_ORIGIN
        s.scale = scale
        s.pos = (280, 230)
        g.children.append(s)
        scene.children.append(g)
        return s, (320, 260)

    return (("scene child", scene_child), ("Frame child", frame_child), ("Grid child", grid_child))


for where, make in plank_cases():
    for scale in (2.0, 3.0):
        s, fulcrum = make(scale)
        tag0 = f"plank ({where}, scale {scale:g})"
        if where != "Grid child":
            s.rotation = 0
            want = (fulcrum[0] - P_ORIGIN[0] * scale, fulcrum[1] - P_ORIGIN[1] * scale, PW * scale, PH * scale)
            check(same_box(bounds_tuple(s.global_bounds), want, 0.02),
                  f"{tag0} level: global_bounds {bounds_tuple(s.global_bounds)} != {want}")
        for deg in (TILT, -TILT, 0.0):
            s.rotation = deg
            tag = f"{tag0} rot={deg:g}"
            check(near(s.to_global(P_ORIGIN), fulcrum, 0.02),
                  f"{tag}: the pivot is at {s.to_global(P_ORIGIN)}, not the fulcrum {fulcrum}")
            left, right = s.to_global((0, P_ORIGIN[1])), s.to_global((PW, P_ORIGIN[1]))
            mid = ((left[0] + right[0]) / 2, (left[1] + right[1]) / 2)
            check(near(mid, fulcrum, 0.02), f"{tag}: the ends {left}, {right} are not symmetric about the fulcrum")
            half = math.hypot(right[0] - left[0], right[1] - left[1]) / 2
            check(abs(half - PW * scale / 2) < 0.02, f"{tag}: half-length {half} != {PW * scale / 2}")
            shoot()
            for local in ((3, P_ORIGIN[1]), (PW - 3, P_ORIGIN[1]), P_ORIGIN, (PW / 2.0, 3)):
                pt = anchor_map(fulcrum, P_ORIGIN, deg, scale, local)
                check(pixel(pt) == PLANK, f"{tag}: pixel at local {local} (screen {pt}) is {pixel(pt)}, not the plank")
            for local in ((-3, P_ORIGIN[1]), (PW + 3, P_ORIGIN[1])):
                pt = anchor_map(fulcrum, P_ORIGIN, deg, scale, local)
                check(pixel(pt) != PLANK, f"{tag}: pixel past the end, local {local} (screen {pt}), is the plank")

        # rocking: animated between the two tilts, the pivot never leaves the fulcrum
        s.rotation = -TILT
        s.animate("rotation", TILT, 0.4, mcrfpy.Easing.EASE_IN_OUT)
        seen = set()
        for _ in range(12):
            mcrfpy.step(0.05)
            seen.add(round(s.rotation, 1))
            check(near(s.to_global(P_ORIGIN), fulcrum, 0.02),
                  f"{tag0} rocking at {s.rotation:.2f}: the pivot is at {s.to_global(P_ORIGIN)}")
            lb = s.global_bounds
            left, right = s.to_global((0, P_ORIGIN[1])), s.to_global((PW, P_ORIGIN[1]))
            check(near(((left[0] + right[0]) / 2, (left[1] + right[1]) / 2), fulcrum, 0.02),
                  f"{tag0} rocking at {s.rotation:.2f}: ends not symmetric")
        check(len(seen) > 4 and abs(s.rotation - TILT) < 0.01, f"{tag0}: the rock did not run ({sorted(seen)})")


# ---------------------------------------------------------------------------------------------
print("3. growing about an anchor: an item about its centre, a bubble about its bottom centre")
ITEM = (90, 200, 120)
ITEM_TEX = solid(ITEM, 16, 16, "<item16>")
clear_scene()
item = mcrfpy.Sprite(texture=ITEM_TEX, sprite_index=0)
item.origin = (8, 8)
item.pos = (100, 100)
scene.children.append(item)
for scale in (1.0, 3.0, 4.0):
    item.scale = scale
    bx, by, bw, bh = bounds_tuple(item.global_bounds)
    check(abs(bx + bw / 2 - 100) < 0.01 and abs(by + bh / 2 - 100) < 0.01 and abs(bw - 16 * scale) < 0.01,
          f"item at scale {scale:g}: global_bounds {(bx, by, bw, bh)} not centred on (100, 100)")
# animated scale, as an item flying to the bag
item.scale = 4.0
item.animate("scale", 3.0, 0.3, mcrfpy.Easing.EASE_IN_OUT)
for _ in range(8):
    mcrfpy.step(0.05)
    bx, by, bw, bh = bounds_tuple(item.global_bounds)
    check(abs(bx + bw / 2 - 100) < 0.01 and abs(by + bh / 2 - 100) < 0.01,
          f"item while its scale animates ({item.scale:.2f}): centre ({bx + bw / 2}, {by + bh / 2})")
shoot()
check(pixel((100, 100)) == ITEM and pixel((100 - 22, 100 + 22)) == ITEM and pixel((100 - 26, 100)) == BG,
      "item at scale 3: drawn pixels are not centred on (100, 100)")

BUBBLE = (240, 240, 250)
BW, BH = 32, 24
BUBBLE_TEX = solid(BUBBLE, BW, BH, "<bubble32x24>")
clear_scene()
bubble = mcrfpy.Sprite(texture=BUBBLE_TEX, sprite_index=0)
bubble.origin = (BW / 2.0, BH)
bubble.pos = (400, 300)
scene.children.append(bubble)
for scale in (1.0, 2.0, 2.9):
    bubble.scale = scale
    bx, by, bw, bh = bounds_tuple(bubble.global_bounds)
    check(abs(bx + bw / 2 - 400) < 0.01 and abs(by + bh - 300) < 0.01 and abs(bh - BH * scale) < 0.01,
          f"bubble at scale {scale:g}: global_bounds {(bx, by, bw, bh)}: its bottom centre left (400, 300)")
    for deg in (-9.0, 9.0):
        bubble.rotation = deg
        check(near(bubble.to_global((BW / 2.0, BH)), (400, 300), 0.02),
              f"bubble at scale {scale:g} rot {deg:g}: the anchor moved to {bubble.to_global((BW / 2.0, BH))}")
    bubble.rotation = 0
bubble.scale = 2.0
shoot()
check(pixel((400, 298)) == BUBBLE and pixel((400, 302)) == BG and pixel((400 - 30, 300 - 46)) == BUBBLE
      and pixel((400 - 34, 298)) == BG, "bubble at scale 2: drawn pixels do not hang above (400, 300)")


# ---------------------------------------------------------------------------------------------
print("4. every rotatable type: origin sits at pos, stays there rotated, clicks match")
COL = (255, 0, 255)
P = (300, 260)


def mk_frame():
    return mcrfpy.Frame(pos=P, size=(60, 40), fill_color=COL), (20, 10), [(30, 20), (5, 5), (55, 35)]


def mk_caption():
    c = mcrfpy.Caption(pos=P, text="HHHH", fill_color=COL)
    c.font_size = 32
    (bx, by), (bw, bh) = c.bounds
    lx, ly = float(bx) - P[0], float(by) - P[1]          # the ink box, in local space
    return c, (lx + 10, ly + 6), [(lx + bw / 2, ly + bh / 2)]


def mk_circle():
    return mcrfpy.Circle(center=P, radius=25, fill_color=COL), (6, -4), [(0, 0), (15, 10), (-18, 0)]


def mk_arc():
    a = mcrfpy.Arc(center=P, radius=30, start_angle=-20, end_angle=200, thickness=10, color=COL)
    return a, (5, 8), [(30, 0), (0, 30), (-29, 3)]


def mk_line():
    l = mcrfpy.Line(start=(P[0] - 35, P[1] - 12), end=(P[0] + 35, P[1] + 12), thickness=8, color=COL)
    return l, (10, 5), [(0, 0), (-30, -10), (30, 10)]


def mk_grid():
    g = mcrfpy.Grid(grid_size=(4, 3), pos=P, size=(64, 48), texture=mcrfpy.default_texture, fill_color=COL)
    return g, (32, 24), [(32, 24), (6, 6), (58, 42)]


for name, mk in (("Frame", mk_frame), ("Caption", mk_caption), ("Circle", mk_circle),
                 ("Arc", mk_arc), ("Line", mk_line), ("GridView", mk_grid)):
    clear_scene()
    d, origin, inside = mk()
    scene.children.append(d)
    hits = []
    d.on_click = lambda pos, button, action: hits.append(action)
    pos = (float(d.pos[0]), float(d.pos[1]))
    b0 = bounds_tuple(d.global_bounds)
    d.origin = origin
    b1 = bounds_tuple(d.global_bounds)
    check((float(d.pos[0]), float(d.pos[1])) == pos, f"{name}: setting origin moved pos {pos} -> {d.pos}")
    check(near(d.to_global(origin), pos), f"{name} rot=0: local origin {origin} is at {d.to_global(origin)}, not pos {pos}")
    check(same_box(b1, (b0[0] - origin[0], b0[1] - origin[1], b0[2], b0[3]), 0.02),
          f"{name} rot=0: bounds with origin {b1} are not the origin-(0, 0) bounds {b0} moved by -origin")
    for deg in (0.0, 37.0, 90.0, -60.0):
        d.rotation = deg
        tag = f"{name} rot={deg:g}"
        check(near(d.to_global(origin), pos, 0.02), f"{tag}: local origin moved to {d.to_global(origin)}")
        bx, by, bw, bh = bounds_tuple(d.global_bounds)
        for local in inside:
            pt = anchor_map(pos, origin, deg, 1.0, local)
            check(bx - 0.5 <= pt[0] <= bx + bw + 0.5 and by - 0.5 <= pt[1] <= by + bh + 0.5,
                  f"{tag}: local {local} lands at {pt}, outside global_bounds {(bx, by, bw, bh)}")
            check(clicked(hits, pt), f"{tag}: click at local {local} (screen {pt}) missed")
        for pt in ((bx - 4, by + bh / 2), (bx + bw + 4, by + bh / 2), (bx + bw / 2, by - 4), (bx + bw / 2, by + bh + 4)):
            check(not clicked(hits, pt), f"{tag}: click at {pt}, outside global_bounds, hit")
        if name != "Caption":
            shoot()
            pt = anchor_map(pos, origin, deg, 1.0, inside[0])
            check(pixel(pt) == COL, f"{tag}: pixel at local {inside[0]} (screen {pt}) is {pixel(pt)}, not drawn")


# ---------------------------------------------------------------------------------------------
print("5. a Frame with an origin: its children sit at its top-left on every render path")
# Plain, clip_children and cache_subtree must agree: the children's space starts at the
# unrotated frame's top-left, pos - origin (here (360, 270)), never at pos (400, 300).
PARENT_COL = (40, 60, 90)
CHILD_COL = (250, 220, 30)
want_px = {(x, y) for x in range(380, 410) for y in range(285, 305)}
results = {}
for mode in ("plain", "clip_children", "cache_subtree"):
    clear_scene()
    holder = mcrfpy.Frame(pos=(400, 300), size=(160, 120), fill_color=PARENT_COL)
    holder.origin = (40, 30)
    if mode == "clip_children":
        holder.clip_children = True
    elif mode == "cache_subtree":
        holder.cache_subtree = True
    child = mcrfpy.Frame(pos=(20, 15), size=(30, 20), fill_color=CHILD_COL)
    holder.children.append(child)
    scene.children.append(holder)
    c_hits = []
    child.on_click = lambda pos, button, action: c_hits.append(action)
    shoot()
    drawn = {(x, y) for x in range(340, 480) for y in range(250, 360) if pixel((x, y)) == CHILD_COL}
    hit_in = clicked(c_hits, (395, 295))
    hit_at_pos = clicked(c_hits, (430, 322))   # where a child drawn at pos would be
    results[mode] = (frozenset(drawn), hit_in, hit_at_pos)
    check(drawn == want_px, f"{mode}: child drawn at {min(drawn, default=None)}..{max(drawn, default=None)}, "
                            f"want (380, 285)..(409, 304)")
    check(hit_in and not hit_at_pos, f"{mode}: child click at its drawn place {hit_in}, at pos {hit_at_pos}")
check(len(set(results.values())) == 1, f"child pixels / clicks differ between render paths: "
      f"{ {m: (len(r[0]), r[1], r[2]) for m, r in results.items()} }")

if failures:
    print(f"FAIL: {len(failures)} failure(s)")
    for msg in failures:
        print("  -", msg)
    sys.exit(1)
print("PASS")
sys.exit(0)
