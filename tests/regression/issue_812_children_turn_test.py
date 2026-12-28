"""#812: children turn with their parent, on every draw path.

A drawable's placement (pos, origin, rotation) is a transform applied to its whole subtree. A
child's `pos` is its offset in the parent's local (turned) frame, so the child is drawn at

    screen = parent.pos + R(parent.rotation) * (child_local - parent.origin)

and turned with it, whether the parent is drawn plainly, with `clip_children`, with
`cache_subtree`, with a shader, or as an opacity group (`opacity < 1`). Before #812 the plain
and opacity-group paths drew children upright at the unrotated box's top-left, about 230 px
from where the texture paths put them.

Sections:
  1. every child kind (Frame, Caption, Sprite, Circle, Arc, Line, Button, Grid) x rotation
     {30, 90, 180} x origin {(0, 0), centre}, plain parent: the child's drawn box is centred on
     the formula above, and at 90 its aspect is swapped;
  2. the five modes (plain, clip_children, cache_subtree, shader, opacity 0.5) draw the child in
     the same place; global_position / to_global agree exactly; at rotation 0 and 90 the plain,
     clip and cache shots are byte-identical inside the box;
  3. a fading Frame inside a turned plain Frame is drawn turned (the opacity group's pass
     carries the outer transform);
  4. nesting: turned plain > unrotated with origin > turned > leaf, and plain > cache > plain;
     to_local(to_global(p)) == p;
  5. an aligned (CENTER) child of a turned Frame with an origin keeps its pos and is drawn at
     the turned parent's centre;
  6. the motivating beaker: graduation Lines and a liquid Frame stay inside the turned outline.

Run with a display.
"""
import math
import os
import sys
import tempfile

import mcrfpy
from mcrfpy import automation

from _png import read_png, rows

BG = (0, 0, 0)
COL = (255, 0, 255)
CROP_W, CROP_H = 420, 400
SHOT = os.path.join(tempfile.mkdtemp(prefix="mcrf812-"), "shot.png")

PASSTHROUGH = """
void main() {
    mcrf_out = texture(mcrf_texture, mcrf_uv);
}
"""
SHADER = mcrfpy.Shader(PASSTHROUGH)
TEX = mcrfpy.Texture.from_bytes(bytes(list(COL) + [255]) * (24 * 16), 24, 16, 24, 16, "<solid812>")

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)
        print("  FAIL: " + msg)
    return cond


scene = mcrfpy.Scene("issue_812")
mcrfpy.current_scene = scene


def clear_scene():
    while len(scene.children):
        scene.children.pop()
    scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=BG))


def shot():
    automation.screenshot(SHOT)
    return read_png(SHOT, CROP_W, CROP_H)


def drawn_box(img, region=None):
    """(x0, y0, x1, y1), half-open, of every pixel that is not the (black) background inside
    region, or None. Rows are scanned with bytes.strip, not pixel by pixel: it is the PNG
    decode, not this, that the test's run time goes to."""
    assert BG == (0, 0, 0)
    w, h, ch, px = img
    x0, y0, x1, y1 = region or (0, 0, w, h)
    x0, y0, x1, y1 = max(0, x0), max(0, y0), min(w, x1), min(h, y1)
    box = None
    for y in range(y0, y1):
        row = px[(y * w + x0) * ch:(y * w + x1) * ch]
        if ch == 4:   # alpha is not colour: drop it
            row = bytes(b for i, b in enumerate(row) if i % 4 != 3)
        lead = len(row) - len(row.lstrip(b"\0"))
        if lead == len(row):
            continue
        trail = len(row) - len(row.rstrip(b"\0"))
        a, b = x0 + lead // 3, x0 + (len(row) - trail - 1) // 3 + 1
        box = (a, y, b, y + 1) if box is None else (min(box[0], a), box[1], max(box[2], b), y + 1)
    return box


def centre(b):
    return ((b[0] + b[2]) / 2.0, (b[1] + b[3]) / 2.0)


def turn(pos, origin, rotation, local):
    """parent = pos + R(rotation) * (local - origin)"""
    a = math.radians(rotation)
    dx, dy = local[0] - origin[0], local[1] - origin[1]
    return (pos[0] + math.cos(a) * dx - math.sin(a) * dy,
            pos[1] + math.sin(a) * dx + math.cos(a) * dy)


def near(a, b, tol):
    return abs(a[0] - b[0]) <= tol and abs(a[1] - b[1]) <= tol


def holder(pos=(200, 170), size=(200, 140), **kw):
    """A parent that draws nothing of its own: only its children reach the screen."""
    return mcrfpy.Frame(pos=pos, size=size, fill_color=(0, 0, 0, 0), outline=0, **kw)


# ---- 1. every child kind, plain parent -------------------------------------------------------

def k_frame():
    return mcrfpy.Frame(pos=(120, 30), size=(50, 24), fill_color=COL)


def k_caption():
    c = mcrfpy.Caption(pos=(110, 40), text="HgH", fill_color=COL)
    c.font_size = 24
    return c


def k_sprite():
    return mcrfpy.Sprite(pos=(120, 30), texture=TEX, sprite_index=0)


def k_circle():
    return mcrfpy.Circle(center=(140, 50), radius=18, fill_color=COL)


def k_arc():
    return mcrfpy.Arc(center=(140, 60), radius=24, start_angle=-20, end_angle=200, thickness=8, color=COL)


def k_line():
    return mcrfpy.Line(start=(110, 30), end=(170, 54), thickness=6, color=COL)


def k_button():
    return mcrfpy.Button(pos=(110, 30), icon="\u2715")


def k_grid():
    return mcrfpy.Grid(grid_size=(3, 2), pos=(120, 30), size=(48, 24), texture=mcrfpy.default_texture,
                       fill_color=COL)


def arc_outline(arc):
    """Points on the arc's inner and outer edges, in its parent's space."""
    c = (arc.center.x, arc.center.y)
    a0, a1 = arc.start_angle, arc.end_angle
    out = []
    for r in (arc.radius - arc.thickness / 2.0, arc.radius + arc.thickness / 2.0):
        for i in range(361):
            t = math.radians(a0 + (a1 - a0) * i / 360.0)
            out.append((c[0] + r * math.cos(t), c[1] + r * math.sin(t)))
    return out


KINDS = [("Frame", k_frame, False), ("Caption", k_caption, True), ("Sprite", k_sprite, False),
         ("Circle", k_circle, False), ("Arc", k_arc, False), ("Line", k_line, False),
         ("Button", k_button, True), ("Grid", k_grid, False)]

print("1. every child kind turns with a plain parent")
for name, make, loose in KINDS:
    # Text and widget labels: the drawn box is the ink, not the layout box; allow for that.
    tol = 3.0 if loose else 1.5
    for rotation in (30.0, 90.0, 180.0):
        for origin in ((0.0, 0.0), (100.0, 70.0)):
            clear_scene()
            p = holder()
            p.origin = origin
            p.rotation = rotation
            child = make()
            p.children.append(child)
            scene.children.append(p)
            (bx, by), (bw, bh) = child.bounds          # unrotated child: its box in the parent
            if name == "Arc":
                # not centrally symmetric: the turned arc's box is the box of its turned outline
                pts = arc_outline(child)
                ab = (min(q[0] for q in pts), min(q[1] for q in pts), max(q[0] for q in pts),
                      max(q[1] for q in pts))
                check(near((ab[0], ab[1]), (bx, by), 1.0) and near((ab[2], ab[3]), (bx + bw, by + bh), 1.0),
                      f"Arc outline box {ab} is not its bounds {child.bounds}: fix arc_outline")
                tp = [turn((p.x, p.y), origin, rotation, q) for q in pts]
                want = centre((min(q[0] for q in tp), min(q[1] for q in tp), max(q[0] for q in tp),
                               max(q[1] for q in tp)))
            else:
                want = turn((p.x, p.y), origin, rotation, (bx + bw / 2.0, by + bh / 2.0))
            b = drawn_box(shot())
            tag = f"{name} rot={rotation:g} origin={origin}"
            if not check(b is not None, f"{tag}: nothing drawn"):
                continue
            got = centre(b)
            check(near(got, want, tol), f"{tag}: drawn centre {got} is not the turned place {want} "
                                        f"(drawn box {b})")
            if rotation == 90.0 and not loose:
                dw, dh = b[2] - b[0], b[3] - b[1]
                check(abs(dw - bh) <= 2 and abs(dh - bw) <= 2,
                      f"{tag}: at 90 the drawn box is {dw}x{dh}, not turned ({bh:g}x{bw:g})")


# ---- 2. the five modes agree -----------------------------------------------------------------

MODES = ("plain", "clip_children", "cache_subtree", "shader", "opacity")


def mode_scene(mode, rotation, origin=(0.0, 0.0)):
    clear_scene()
    p = holder()
    p.origin = origin
    p.rotation = rotation
    if mode == "clip_children":
        p.clip_children = True
    elif mode == "cache_subtree":
        p.cache_subtree = True
    elif mode == "shader":
        p.shader = SHADER
    elif mode == "opacity":
        p.opacity = 0.5
    a = mcrfpy.Frame(pos=(150, 10), size=(40, 20), fill_color=COL)
    b = mcrfpy.Circle(center=(40, 100), radius=15, fill_color=COL)
    p.children.append(a)
    p.children.append(b)
    scene.children.append(p)
    return p, a, b


print("2. plain, clip_children, cache_subtree, shader and opacity place children alike")
for rotation in (0.0, 30.0, 90.0):
    for origin in ((0.0, 0.0), (100.0, 70.0)):
        ref = None
        ref_rows = None
        for mode in MODES:
            p, a, b = mode_scene(mode, rotation, origin)
            img = shot()
            # each child alone: the Frame's region is its own turned place, the Circle's likewise
            pa = turn((p.x, p.y), origin, rotation, (170, 20))
            pb = turn((p.x, p.y), origin, rotation, (40, 100))
            ba = drawn_box(img, (int(pa[0]) - 30, int(pa[1]) - 30, int(pa[0]) + 30, int(pa[1]) + 30))
            bb = drawn_box(img, (int(pb[0]) - 20, int(pb[1]) - 20, int(pb[0]) + 20, int(pb[1]) + 20))
            tag = f"rot={rotation:g} origin={origin} {mode}"
            if not check(ba is not None and bb is not None, f"{tag}: a child is not at its turned place"):
                continue
            check(near(centre(ba), pa, 1.5), f"{tag}: Frame child centred at {centre(ba)}, want {pa}")
            check(near(centre(bb), pb, 1.5), f"{tag}: Circle child centred at {centre(bb)}, want {pb}")
            values = (tuple(a.global_position), tuple(b.global_position), tuple(a.to_global((5, 5))),
                      tuple(p.to_global((7, 9))))
            if ref is None:
                ref = (ba, bb, values)
            else:
                check(all(abs(u - v) <= 1 for u, v in zip(ba + bb, ref[0] + ref[1])),
                      f"{tag}: child boxes {ba} {bb} differ from plain's {ref[0]} {ref[1]}")
                check(values == ref[2], f"{tag}: global_position / to_global {values} != plain's {ref[2]}")
            if rotation in (0.0, 90.0) and origin == (0.0, 0.0) and mode in ("plain", "clip_children",
                                                                              "cache_subtree"):
                # the turned box's screen rectangle: children are inside it, there is no outline
                if rotation == 0.0:
                    region = (200, 170, 400, 310)
                else:
                    region = (60, 170, 200, 370)
                r = rows(img, region)
                if ref_rows is None:
                    ref_rows = r
                else:
                    check(r == ref_rows, f"{tag}: pixels inside the box differ from the plain path's")


# ---- 3. the opacity group carries an outer turn ----------------------------------------------

print("3. a fading Frame inside a turned plain Frame is drawn turned")
boxes = {}
for inner_mode in ("opacity", "cache_subtree"):
    clear_scene()
    outer = holder()
    outer.rotation = 30
    fade = mcrfpy.Frame(pos=(20, 20), size=(160, 100), fill_color=(0, 0, 0, 0), outline=0)
    if inner_mode == "opacity":
        fade.opacity = 0.5
    else:
        fade.cache_subtree = True
    leaf = mcrfpy.Frame(pos=(100, 10), size=(40, 30), fill_color=COL)
    fade.children.append(leaf)
    outer.children.append(fade)
    scene.children.append(outer)
    want = turn((outer.x, outer.y), (0, 0), 30, (20 + 100 + 20, 20 + 10 + 15))
    b = drawn_box(shot())
    if check(b is not None, f"{inner_mode}: nothing drawn"):
        check(near(centre(b), want, 1.5), f"{inner_mode} inside a turned Frame: drawn at {centre(b)}, want {want}")
        boxes[inner_mode] = b
if len(boxes) == 2:
    check(all(abs(u - v) <= 1 for u, v in zip(boxes["opacity"], boxes["cache_subtree"])),
          f"opacity group {boxes['opacity']} != cache_subtree {boxes['cache_subtree']}")


# ---- 4. nesting ------------------------------------------------------------------------------

print("4. nested turned containers")
clear_scene()
l1 = holder(pos=(200, 150), size=(240, 200))
l1.rotation = 30
l2 = mcrfpy.Frame(pos=(120, 100), size=(100, 80), fill_color=(0, 0, 0, 0), outline=0)
l2.origin = (50, 40)                       # unrotated, with an origin
l3 = mcrfpy.Frame(pos=(30, 20), size=(60, 40), fill_color=(0, 0, 0, 0), outline=0)
l3.rotation = 45
leaf = mcrfpy.Frame(pos=(10, 5), size=(20, 10), fill_color=COL)
l3.children.append(leaf)
l2.children.append(l3)
l1.children.append(l2)
scene.children.append(l1)
# the leaf's centre (20, 10) in l3, then l3 -> l2 -> l1 -> screen
p3 = turn((l3.x, l3.y), (0, 0), 45, (20, 10))
p2 = turn((l2.x, l2.y), (50, 40), 0, p3)
want = turn((l1.x, l1.y), (0, 0), 30, p2)
b = drawn_box(shot())
if check(b is not None, "nested: nothing drawn"):
    check(near(centre(b), want, 1.5), f"nested plain: leaf drawn at {centre(b)}, want {want}")
g = leaf.to_global((20, 10))
check(near(tuple(g), turn((l1.x, l1.y), (0, 0), 30, turn((l2.x, l2.y), (50, 40), 0,
                                                            turn((l3.x, l3.y), (0, 0), 45, (30, 15)))), 0.01),
      f"nested: leaf.to_global((20, 10)) = {g}")
for pt in ((0, 0), (3, 7), (20, 10)):
    back = leaf.to_local(leaf.to_global(pt))
    check(near(tuple(back), pt, 1e-3), f"nested: to_local(to_global({pt})) = {back}")

# plain > cache > plain
clear_scene()
o = holder(pos=(200, 150), size=(240, 200))
o.rotation = 30
mid = mcrfpy.Frame(pos=(40, 30), size=(160, 120), fill_color=(0, 0, 0, 0), outline=0, cache_subtree=True)
mid.rotation = -60
inner = mcrfpy.Frame(pos=(60, 40), size=(80, 60), fill_color=(0, 0, 0, 0), outline=0)
inner.rotation = 30
leaf = mcrfpy.Frame(pos=(20, 20), size=(24, 12), fill_color=COL)
inner.children.append(leaf)
mid.children.append(inner)
o.children.append(mid)
scene.children.append(o)
want = turn((o.x, o.y), (0, 0), 30, turn((mid.x, mid.y), (0, 0), -60, turn((inner.x, inner.y), (0, 0), 30, (32, 26))))
b = drawn_box(shot())
if check(b is not None, "plain>cache>plain: nothing drawn"):
    check(near(centre(b), want, 1.5), f"plain>cache>plain: leaf drawn at {centre(b)}, want {want}")


# ---- 5. alignment ----------------------------------------------------------------------------

print("5. an aligned child sits at the turned parent's centre")
clear_scene()
box = holder(pos=(200, 150), size=(160, 100))
kid = mcrfpy.Frame(size=(20, 20), align=mcrfpy.Alignment.CENTER, fill_color=COL)
box.children.append(kid)
scene.children.append(box)
before = (kid.x, kid.y)
box.origin = (80, 50)
box.rotation = 30
box.w = 160   # realigns children
check((kid.x, kid.y) == before == (70, 40), f"aligned child pos moved: {before} -> {(kid.x, kid.y)}")
b = drawn_box(shot())
if check(b is not None, "aligned: nothing drawn"):
    check(near(centre(b), (200, 150), 1.5), f"aligned child drawn at {centre(b)}, not the parent's centre")


# ---- 6. the beaker ---------------------------------------------------------------------------

print("6. the tipping beaker: graduations and liquid stay inside the turned glass")
clear_scene()
GLASS = (90, 90, 90)
beaker = mcrfpy.Frame(pos=(220, 260), size=(80, 160), fill_color=GLASS, outline=0)
beaker.origin = (40, 160)          # pivot at the base
liquid = mcrfpy.Frame(pos=(6, 70), size=(68, 84), fill_color=(0, 0, 255))
beaker.children.append(liquid)
for i in range(4):
    beaker.children.append(mcrfpy.Line(start=(8, 30 + 30 * i), end=(30, 30 + 30 * i), thickness=2, color=COL))
scene.children.append(beaker)
beaker.rotation = 50
w, h, ch, px = img = shot()
outside = 0
inside_parts = 0
for y in range(h):
    for x in range(w):
        i = (y * w + x) * ch
        rgb = (px[i], px[i + 1], px[i + 2])
        if rgb == (0, 0, 255) or rgb == COL:
            inside_parts += 1
            # back into the glass's local space: every part pixel must be inside its box
            local = beaker.to_local((x + 0.5, y + 0.5))
            if not (-1 <= local.x <= 81 and -1 <= local.y <= 161):
                outside += 1
check(inside_parts > 1000, f"beaker: liquid and graduations drawn ({inside_parts} px)")
check(outside == 0, f"beaker: {outside} liquid/graduation pixels lie outside the turned glass")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
