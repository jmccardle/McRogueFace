"""#812 (phase C2): global_bounds is tight through turned parents.

global_bounds is the axis-aligned box, in game coordinates, of what a drawable draws: its local
shape taken through the whole parent chain (localToGlobal: every ancestor's placement, a
ScrollView's scroll, a Grid's camera, the scene's pos). Before, it took `bounds` (already an
axis-aligned box in the parent) and boxed that box's corners through the chain, which under a
turned ancestor is a box of a box: up to twice the area (a 45-degree child of a -45-degree
parent came out as a 2x-area square instead of its own unrotated box).

Sections:
  1. nested turned parents (plain Frame turned 35 about its centre > Frame turned -60 > leaf),
     every leaf kind: global_bounds against the drawn pixels' box. A pixel is drawn when its
     centre is inside the shape, so each edge of the exact box lies within 1 px of the drawn
     box's edge. A Caption's shape is its glyph box (as for `bounds`), so its global_bounds is
     the box of the turned glyph box exactly, and its antialiased ink lies inside (2 px);
  2. the case in the issue: a child at +45 in a parent at -45 has global_bounds == its own
     unrotated box (not the box of the box);
  3. exactness without pixels: Circle, Arc and Line global_bounds equal the box of their outline
     sampled densely through to_global (a ScrollView scroll and a Grid camera with zoom and
     camera_rotation in the chain); a Circle keeps 2r x 2r under any turn;
  4. translation-only chains are unchanged to the float: unparented global_bounds == bounds,
     and nested unrotated Frames add their positions exactly;
  5. #692 item 1: an unparented turned Frame, Line, Arc and Circle has local `bounds` equal to
     the drawn pixels' box (the rule "bounds is the axis-aligned box of what is drawn").

Run with a display.
"""
import math
import os
import struct
import sys
import tempfile

import mcrfpy
from mcrfpy import automation

from _png import read_png

BG = (0, 0, 0)
COL = (255, 0, 255)
CROP_W, CROP_H = 640, 560
SHOT = os.path.join(tempfile.mkdtemp(prefix="mcrf812gb-"), "shot.png")
TEX = mcrfpy.Texture.from_bytes(bytes(list(COL) + [255]) * (24 * 16), 24, 16, 24, 16, "<solid812gb>")

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)
        print("  FAIL: " + msg)
    return cond


scene = mcrfpy.Scene("issue_812_gb")
mcrfpy.current_scene = scene


def clear_scene():
    while len(scene.children):
        scene.children.pop()
    scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=BG))


def drawn_box():
    """(x0, y0, x1, y1), half-open, of every non-background pixel of the crop, or None."""
    automation.screenshot(SHOT)
    w, h, ch, px = read_png(SHOT, CROP_W, CROP_H)
    box = None
    for y in range(h):
        row = px[y * w * ch:(y + 1) * w * ch]
        if ch == 4:
            row = bytes(b for i, b in enumerate(row) if i % 4 != 3)
        lead = len(row) - len(row.lstrip(b"\0"))
        if lead == len(row):
            continue
        trail = len(row) - len(row.rstrip(b"\0"))
        a, b = lead // 3, (len(row) - trail - 1) // 3 + 1
        box = (a, y, b, y + 1) if box is None else (min(box[0], a), box[1], max(box[2], b), y + 1)
    return box


def edges(gb):
    (x, y), (w, h) = gb
    return (x, y, x + w, y + h)


def close_edges(a, b, tol):
    return all(abs(p - q) <= tol for p, q in zip(a, b))


def area(e):
    return (e[2] - e[0]) * (e[3] - e[1])


def holder(pos, size, **kw):
    """A parent that draws nothing of its own."""
    return mcrfpy.Frame(pos=pos, size=size, fill_color=(0, 0, 0, 0), outline=0, **kw)


def box_of(points):
    return (min(p[0] for p in points), min(p[1] for p in points),
            max(p[0] for p in points), max(p[1] for p in points))


def f32(v):
    return struct.unpack("f", struct.pack("f", v))[0]


def g(d, p):
    v = d.to_global(p)
    return (v.x, v.y)


# ---- leaf kinds ------------------------------------------------------------------------------

def k_frame():
    return mcrfpy.Frame(pos=(40, 20), size=(70, 26), fill_color=COL, outline=0)


def k_caption():
    c = mcrfpy.Caption(pos=(30, 20), text="HgHgH", fill_color=COL)
    c.font_size = 28
    return c


def k_sprite():
    return mcrfpy.Sprite(pos=(40, 20), texture=TEX, sprite_index=0, scale_x=3.0, scale_y=1.5)


def k_circle():
    return mcrfpy.Circle(center=(70, 40), radius=22, fill_color=COL, outline=0)


def k_arc():
    return mcrfpy.Arc(center=(70, 50), radius=28, start_angle=-30, end_angle=150, thickness=10, color=COL)


def k_line():
    return mcrfpy.Line(start=(30, 20), end=(120, 56), thickness=8, color=COL)


def k_grid():
    return mcrfpy.Grid(grid_size=(4, 2), pos=(40, 20), size=(64, 32), texture=mcrfpy.default_texture,
                       fill_color=COL)


KINDS = [("Frame", k_frame, 1.0), ("Caption", k_caption, 2.0), ("Sprite", k_sprite, 1.0),
         ("Circle", k_circle, 1.0), ("Arc", k_arc, 1.0), ("Line", k_line, 1.0), ("Grid", k_grid, 1.0)]


def nested(leaf):
    outer = holder((320, 280), (200, 160))
    outer.origin = (100, 80)
    outer.rotation = 35.0
    mid = holder((30, 20), (160, 120))
    mid.origin = (20, 10)
    mid.rotation = -60.0
    outer.children.append(mid)
    mid.children.append(leaf)
    scene.children.append(outer)
    return outer, mid


# ---- 1. nested turned parents vs pixels -------------------------------------------------------

print("1. nested turned parents: global_bounds is the drawn box")
for name, make, tol in KINDS:
    for leaf_rotation in (0.0, 20.0):
        clear_scene()
        leaf = make()
        leaf.rotation = leaf_rotation
        nested(leaf)
        want = drawn_box()
        if not check(want is not None, f"{name} rot {leaf_rotation}: nothing drawn"):
            continue
        got = edges(leaf.global_bounds)
        if name == "Caption":
            # A Caption's shape is its glyph box, as for `bounds`: turned, its box is the box of
            # the turned glyph box, which the ink (not a rectangle) need not reach. So: exactly
            # the turned glyph box, and the ink inside it.
            twin = make()
            (tx, ty), (tw, th) = twin.bounds
            lx, ly = tx - twin.x, ty - twin.y
            corners = [g(leaf, (lx + u, ly + v)) for u in (0, tw) for v in (0, th)]
            check(close_edges(got, box_of(corners), 1e-2),
                  f"Caption rot {leaf_rotation}: global_bounds {got} != turned glyph box {box_of(corners)}")
            check(all(got[i] - tol <= want[i] for i in (0, 1)) and all(want[i] <= got[i] + tol for i in (2, 3)),
                  f"Caption rot {leaf_rotation}: ink {want} outside global_bounds {got}")
            continue
        check(close_edges(got, want, tol),
              f"{name} rot {leaf_rotation}: global_bounds edges {tuple(round(v, 2) for v in got)} "
              f"!= drawn {want} (tol {tol})")

# ---- 2. +45 inside -45 ---------------------------------------------------------------------------

print("2. a +45 child of a -45 parent: its unrotated box")
clear_scene()
parent = holder((300, 300), (200, 200))
parent.rotation = -45.0
child = mcrfpy.Frame(pos=(60, 40), size=(80, 30), fill_color=COL, outline=0)
child.rotation = 45.0
parent.children.append(child)
scene.children.append(parent)
got = edges(child.global_bounds)
corner = g(child, (0, 0))
want = (corner[0], corner[1], corner[0] + 80, corner[1] + 30)
check(close_edges(got, want, 1e-3), f"+45 in -45: global_bounds {got} != unrotated box {want}")
db = drawn_box()
check(db is not None and close_edges(got, db, 1.0), f"+45 in -45: global_bounds {got} != drawn {db}")
check(abs(area(got) - 80 * 30) < 0.5, f"+45 in -45: area {area(got)} is not 80 x 30 (a box of a box?)")

# ---- 3. exactness through every link of the chain ----------------------------------------------

print("3. Circle, Arc, Line: exact through ScrollView scroll and Grid camera")


def circle_outline(c):
    r = c.radius + max(0.0, c.outline)
    return [(r * math.cos(math.radians(t / 10.0)), r * math.sin(math.radians(t / 10.0))) for t in range(3600)]


def arc_outline(a):
    pts = []
    a0, a1 = a.start_angle, a.end_angle
    for r in (max(0.0, a.radius - a.thickness / 2.0), a.radius + a.thickness / 2.0):
        for i in range(3601):
            t = math.radians(a0 + (a1 - a0) * i / 3600.0)
            pts.append((r * math.cos(t), r * math.sin(t)))
    return pts


def line_quad(l):
    # Local space: the midpoint is (0, 0) (pos), the quad is the endpoints widened across.
    sx, sy = l.start.x - l.pos.x, l.start.y - l.pos.y
    ex, ey = l.end.x - l.pos.x, l.end.y - l.pos.y
    dx, dy = ex - sx, ey - sy
    n = math.hypot(dx, dy)
    px, py = -dy / n * l.thickness / 2.0, dx / n * l.thickness / 2.0
    return [(sx + px, sy + py), (ex + px, ey + py), (ex - px, ey - py), (sx - px, sy - py)]


def chains():
    """(label, attach(leaf)) for chains that exercise each link."""
    def frames(leaf):
        clear_scene()
        nested(leaf)

    def scroll(leaf):
        clear_scene()
        outer = holder((300, 260), (260, 200))
        outer.rotation = 25.0
        sv = mcrfpy.ScrollView(pos=(20, 20), size=(200, 150))
        outer.children.append(sv)
        sv.children.append(leaf)
        sv.children.append(mcrfpy.Frame(pos=(0, 0), size=(400, 600), fill_color=(0, 0, 0, 0)))
        sv.scroll = (0, 25)
        scene.children.append(outer)

    def grid(leaf):
        clear_scene()
        outer = holder((280, 240), (300, 240))
        outer.rotation = -15.0
        gv = mcrfpy.Grid(grid_size=(20, 20), pos=(10, 10), size=(240, 200), texture=mcrfpy.default_texture)
        gv.zoom = 2.0
        gv.camera_rotation = 30.0
        gv.center = (90, 70)
        outer.children.append(gv)
        gv.children.append(leaf)
        scene.children.append(outer)

    def offset_scene(leaf):
        clear_scene()
        outer = holder((200, 200), (200, 200))
        outer.rotation = 70.0
        outer.children.append(leaf)
        scene.children.append(outer)

    return [("frames", frames), ("scrollview", scroll), ("grid", grid), ("turned", offset_scene)]


SHAPES = [("Circle", lambda: mcrfpy.Circle(center=(60, 50), radius=21, fill_color=COL, outline=3),
           circle_outline),
          ("Arc", lambda: mcrfpy.Arc(center=(60, 50), radius=30, start_angle=200, end_angle=-40,
                                     thickness=9, color=COL), arc_outline),
          ("Arc360", lambda: mcrfpy.Arc(center=(60, 50), radius=30, start_angle=10, end_angle=370,
                                        thickness=9, color=COL), arc_outline),
          ("Line", lambda: mcrfpy.Line(start=(20, 30), end=(110, 70), thickness=7, color=COL), line_quad)]

for chain, attach in chains():
    for name, make, outline in SHAPES:
        for own in (0.0, 33.0):
            leaf = make()
            leaf.rotation = own
            if name == "Line":
                leaf.origin = (5, -3)
            attach(leaf)
            want = box_of([g(leaf, p) for p in outline(leaf)])
            got = edges(leaf.global_bounds)
            check(close_edges(got, want, 2e-2),
                  f"{name} via {chain} rot {own}: global_bounds {tuple(round(v, 3) for v in got)} "
                  f"!= sampled outline {tuple(round(v, 3) for v in want)}")
            if name == "Circle" and chain != "grid":
                r = 2 * (leaf.radius + leaf.outline)
                check(abs((got[2] - got[0]) - r) < 1e-3 and abs((got[3] - got[1]) - r) < 1e-3,
                      f"Circle via {chain}: global size {got[2] - got[0]}x{got[3] - got[1]} != {r}x{r}")

# ---- 4. translation-only chains: exactly unchanged ----------------------------------------------

print("4. translation-only chains are unchanged to the float")
clear_scene()
for name, make, _ in KINDS + [("Arc360", SHAPES[2][1], 0)]:
    leaf = make()
    leaf.rotation = 17.0
    check(tuple(leaf.global_bounds[0]) == tuple(leaf.bounds[0]) and
          tuple(leaf.global_bounds[1]) == tuple(leaf.bounds[1]),
          f"{name} unparented: global_bounds {leaf.global_bounds} != bounds {leaf.bounds}")
    a = holder((13.25, 7.5), (300, 300))
    b = holder((101.125, 55.75), (200, 200))
    scene.children.append(a)
    a.children.append(b)
    b.children.append(leaf)
    (bx, by), (bw, bh) = leaf.bounds
    (gx, gy), (gw, gh) = leaf.global_bounds
    check(gw == bw and gh == bh, f"{name} translated: size {gw}x{gh} != bounds size {bw}x{bh}")
    # The chain adds the parent's position, then the grandparent's, in float32.
    wx, wy = f32(f32(bx + 101.125) + 13.25), f32(f32(by + 55.75) + 7.5)
    check(gx == wx and gy == wy,
          f"{name} translated: corner ({gx}, {gy}) != bounds corner + offsets ({wx}, {wy})")

# ---- 5. #692 item 1: local bounds of a turned drawable is what is drawn ------------------------

print("5. #692 item 1: bounds of a turned Frame, Line, Arc, Circle is the drawn box")
for name, make, tol in [("Frame", lambda: mcrfpy.Frame(pos=(300, 250), size=(120, 50), fill_color=COL, outline=0), 1.0),
                        ("Line", lambda: mcrfpy.Line(start=(250, 230), end=(380, 300), thickness=9, color=COL), 1.0),
                        ("Arc", lambda: mcrfpy.Arc(center=(300, 260), radius=40, start_angle=-10, end_angle=120,
                                                   thickness=12, color=COL), 1.0),
                        ("Circle", lambda: mcrfpy.Circle(center=(300, 260), radius=30, fill_color=COL, outline=0), 1.0)]:
    clear_scene()
    d = make()
    d.origin = (15, 6)
    d.rotation = 40.0
    scene.children.append(d)
    want = drawn_box()
    got = edges(d.bounds)
    check(want is not None and close_edges(got, want, tol),
          f"{name}: bounds {tuple(round(v, 2) for v in got)} != drawn {want}")

if failures:
    print(f"FAIL: {len(failures)} check(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
