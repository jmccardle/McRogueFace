"""#812 phase D: grid contents are pixel-scaled, so zoom scales a child like an entity.

A Grid child of size (w, h) at grid-world `pos` is drawn zoom*w by zoom*h at
grid.pos + (pos - camera_top_left) * zoom. Hit-testing and global_bounds already said so;
the draw used to leave the child unzoomed. Ground truth is the screenshot.

Run with a display.
"""
import math
import os
import sys
import tempfile

import mcrfpy
from mcrfpy import automation

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # --exec does not
from _png import read_png  # noqa: E402

TMPDIR = tempfile.mkdtemp(prefix="mcrf812d_")
failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


GX, GY, GW, GH = 100, 100, 320, 240
REGION = (GX, GY, GX + GW, GY + GH)
CROP = (448, 352)
MAGENTA = (255, 0, 255)
CHILD, CHILD_SIZE = (96, 64), (10, 10)
P = mcrfpy.InputState.PRESSED
LEFT = mcrfpy.MouseButton.LEFT


def shot(name):
    path = os.path.join(TMPDIR, name + ".png")
    mcrfpy.step(0)
    automation.screenshot(path)
    return read_png(path, *CROP)


def bbox(img, pred, region=REGION):
    w, h, ch, px = img
    x0, y0, x1, y1 = region
    xs, ys = [], []
    for y in range(y0, y1):
        for x in range(x0, x1):
            i = (y * w + x) * ch
            if pred(tuple(px[i:i + 3])):
                xs.append(x)
                ys.append(y)
    if not xs:
        return None
    return (min(xs), min(ys), max(xs) + 1, max(ys) + 1)


def is_magenta(c):
    return c == MAGENTA


def magentaish(c):
    return c[0] > 120 and c[2] > 120 and c[1] < 100


def not_black(c):
    return c != (0, 0, 0)


def build(center, zoom, rotation=0.0):
    scene = mcrfpy.Scene("s812d")
    scene.activate()
    grid = mcrfpy.Grid(grid_size=(40, 30), pos=(GX, GY), size=(GW, GH), texture=mcrfpy.default_texture)
    grid.fill_color = mcrfpy.Color(0, 0, 0)
    for layer in list(grid.layers):
        grid.remove_layer(layer)
    grid.zoom = zoom
    grid.center = center
    grid.camera_rotation = rotation
    scene.children.append(grid)
    return scene, grid


def top_left(center, zoom):
    return (int(center[0] - GW / 2.0 / zoom), int(center[1] - GH / 2.0 / zoom))


def expected_box(center, zoom, size):
    tl = top_left(center, zoom)
    x = round(GX + (CHILD[0] - tl[0]) * zoom)
    y = round(GY + (CHILD[1] - tl[1]) * zoom)
    return (x, y, x + round(size[0] * zoom), y + round(size[1] * zoom))


CASES = [("zoom 1", (160, 120), 1.0), ("zoom 2", (160, 120), 2.0),
         ("zoom 2 panned", (140, 100), 2.0), ("zoom 0.5", (320, 240), 0.5)]

print("1. Frame child: drawn size and place, bounds, clicks")
for label, center, zoom in CASES:
    scene, grid = build(center, zoom)
    hits = []
    f = mcrfpy.Frame(pos=CHILD, size=CHILD_SIZE, fill_color=mcrfpy.Color(*MAGENTA))
    f.outline = 0
    f.on_click = lambda pos, b, a, hits=hits: hits.append((pos.x, pos.y)) or True
    grid.children.append(f)
    ex = expected_box(center, zoom, CHILD_SIZE)
    box = bbox(shot("frame_%s_%s" % (label, zoom)), is_magenta)
    check(box == ex, "%s: drawn box %s, expected %s" % (label, box, ex))
    gb = f.global_bounds
    check(gb is not None and abs(gb[0].x - ex[0]) <= 1 and abs(gb[0].y - ex[1]) <= 1
          and abs(gb[1].x - (ex[2] - ex[0])) <= 1 and abs(gb[1].y - (ex[3] - ex[1])) <= 1,
          "%s: global_bounds %s matches the drawn box" % (label, gb))
    x0, y0, x1, y1 = ex
    for tag, pt, want in [("inside tl", (x0 + 1, y0 + 1), 1), ("inside br", (x1 - 2, y1 - 2), 1),
                          ("left of", (x0 - 2, (y0 + y1) // 2), 0), ("right of", (x1 + 1, (y0 + y1) // 2), 0),
                          ("above", ((x0 + x1) // 2, y0 - 2), 0), ("below", ((x0 + x1) // 2, y1 + 1), 0)]:
        hits.clear()
        automation.mouseDown(pt)
        automation.mouseUp(pt)
        check(len(hits) == want * 1 or (want and len(hits) >= 1),
              "%s: click %s %s -> %d hit(s), want %s" % (label, tag, pt, len(hits), "some" if want else "none"))

print("2. Sprite child draws at zoom * its size")
for label, center, zoom in CASES:
    scene, grid = build(center, zoom)
    s = mcrfpy.Sprite(pos=CHILD, texture=mcrfpy.default_texture, sprite_index=84)
    grid.children.append(s)
    ex = expected_box(center, zoom, (16, 16))
    box = bbox(shot("sprite_%s" % label.replace(" ", "_")), not_black)
    ok = box is not None and box[0] >= ex[0] - 1 and box[1] >= ex[1] - 1 and box[2] <= ex[2] + 1 and box[3] <= ex[3] + 1
    check(ok, "%s: sprite ink %s inside the zoomed 16x16 box %s" % (label, box, ex))
    if zoom != 1.0 and box:
        check((box[2] - box[0]) >= 0.5 * 16 * zoom, "%s: ink width %d is zoomed" % (label, box[2] - box[0]))
    gb = s.global_bounds
    check(abs(gb[0].x - ex[0]) <= 1 and abs(gb[1].x - 16 * zoom) <= 1,
          "%s: sprite global_bounds %s" % (label, gb))

print("3. Caption child grows with zoom")
inks = {}
for label, center, zoom in CASES[:2]:
    scene, grid = build(center, zoom)
    c = mcrfpy.Caption(text="#", pos=CHILD, font_size=16, fill_color=mcrfpy.Color(*MAGENTA))
    c.outline = 0
    grid.children.append(c)
    inks[zoom] = bbox(shot("caption_%s" % zoom), magentaish)
    gb = c.global_bounds
    box = inks[zoom]
    check(box is not None and box[0] >= gb[0].x - 2 and box[1] >= gb[0].y - 2
          and box[2] <= gb[0].x + gb[1].x + 2 and box[3] <= gb[0].y + gb[1].y + 2,
          "zoom %s: caption ink %s inside global_bounds %s" % (zoom, box, gb))
a, b = inks[1.0], inks[2.0]
check(a and b and abs((b[3] - b[1]) - 2 * (a[3] - a[1])) <= 2, "caption ink height doubles at zoom 2 (%s, %s)" % (a, b))

print("4. entity and child at the same cell align and grow together")
for zoom in (1.0, 2.0):
    scene, grid = build((160, 120), zoom)
    tex = mcrfpy.default_texture
    e = mcrfpy.Entity(grid_pos=(6, 4), texture=tex, sprite_index=84)
    grid.entities.append(e)
    s = mcrfpy.Sprite(pos=(6 * 16, 4 * 16), texture=tex, sprite_index=84)
    grid.children.append(s)
    img_e = None
    # draw the entity alone, then the child alone, compare ink boxes
    s.visible = False
    img_e = bbox(shot("ent_%s" % zoom), not_black)
    s.visible = True
    e.visible = False
    img_c = bbox(shot("child_%s" % zoom), not_black)
    check(img_e is not None and img_e == img_c, "zoom %s: entity ink %s == child ink %s" % (zoom, img_e, img_c))

print("5. camera rotation + zoom: the child turns with the grid and stays under its hit area")
for rot in (90.0, 30.0):
    scene, grid = build((101, 69), 2.0, rot)
    hits = []
    f = mcrfpy.Frame(pos=CHILD, size=CHILD_SIZE, fill_color=mcrfpy.Color(*MAGENTA))
    f.outline = 0
    f.on_click = lambda pos, b, a, hits=hits: hits.append(1) or True
    grid.children.append(f)
    img = shot("rot_%s" % rot)
    box = bbox(img, is_magenta)
    if rot != 90.0:
        box = bbox(img, magentaish)
    check(box is not None, "rot %s: child drawn" % rot)
    if box:
        gb = f.global_bounds
        cx, cy = (box[0] + box[2]) / 2, (box[1] + box[3]) / 2
        check(abs(gb[0].x + gb[1].x / 2 - cx) <= 2 and abs(gb[0].y + gb[1].y / 2 - cy) <= 2,
              "rot %s: global_bounds centre %s matches drawn centre %s" % (rot, (gb[0].x + gb[1].x / 2, gb[0].y + gb[1].y / 2), (cx, cy)))
        if rot == 90.0:
            check(box[2] - box[0] == 20 and box[3] - box[1] == 20, "rot 90: drawn %s is 20x20 (10 * zoom 2)" % (box,))
        hits.clear()
        automation.mouseDown((int(cx), int(cy)))
        automation.mouseUp((int(cx), int(cy)))
        check(len(hits) >= 1, "rot %s: click on the drawn centre hits" % rot)

print("=" * 50)
if failures:
    print("FAIL (%d)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
