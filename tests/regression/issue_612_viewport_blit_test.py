"""#612 -- Viewport3D draws its FBO's colour texture directly (no per-frame CPU readback).

The 3D pass now renders into the sf::Texture the viewport draws as a sprite (V flipped by
the texture rect), instead of glReadPixels + CPU flip + re-upload every frame. Checked here,
headless (the windowed paths are covered by issue_606_*):
  * orientation: the top of the 3D frame is at the top of the viewport (sky above ground);
  * coverage: at a non-integer scale (render 320x240 -> 500x300 at an odd position) the
    sprite covers exactly the viewport rect, no gap, no overdraw;
  * opacity: the viewport's UIDrawable opacity is applied (the readback blit ignored it);
  * render_resolution changed after the first draw: the FBO and its texture are rebuilt
    and the next frame renders at the new size.
"""
import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _png  # noqa: E402
import mcrfpy  # noqa: E402
from mcrfpy import automation  # noqa: E402

failures = []
TMP = tempfile.mkdtemp(prefix="mcrf612_")
SKY = (40, 60, 200)
WHITE = (255, 255, 255)


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def shot(name):
    path = os.path.join(TMP, name + ".png")
    assert automation.screenshot(path) is True
    return _png.read_png(path)


def px(img, x, y):
    w, h, ch, p = img
    i = (y * w + x) * ch
    return tuple(p[i:i + 3])


scene = mcrfpy.Scene("i612")
backdrop = mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=mcrfpy.Color(*WHITE))
scene.children.append(backdrop)
VX, VY, VW, VH = 37, 51, 500, 300
vp = mcrfpy.Viewport3D(pos=(VX, VY), size=(VW, VH), render_resolution=(320, 240), fov=60.0,
                       camera_pos=(8.0, 3.0, 1.0), camera_target=(8.0, 0.0, 12.0),
                       bg_color=mcrfpy.Color(*SKY), enable_fog=False, enable_dither=False,
                       enable_vertex_snap=False)
scene.children.append(vp)
hm = mcrfpy.HeightMap((16, 16))
hm.fill(0.0)
vp.build_terrain(layer_name="ground", heightmap=hm, y_scale=1.0, cell_size=1.0)
r, g, b = (mcrfpy.HeightMap((16, 16)) for _ in range(3))
r.fill(0.1)
g.fill(0.8)
b.fill(0.1)
vp.apply_terrain_colors("ground", r, g, b)
scene.activate()


def is_ground(c):
    return c[1] > c[0] + 40 and c[1] > c[2] + 40


img = shot("base")
# Orientation: sky at the top of the viewport, ground at the bottom.
check(px(img, VX + VW // 2, VY + 3) == SKY, "top of the viewport is sky: %r" % (px(img, VX + VW // 2, VY + 3),))
check(is_ground(px(img, VX + VW // 2, VY + VH - 3)), "bottom of the viewport is ground: %r" % (px(img, VX + VW // 2, VY + VH - 3),))
# Coverage: every pixel inside the rect is the viewport's, the white backdrop right outside.
w, h, ch, p = img
inside_white = sum(1 for y in range(VY, VY + VH) for x in range(VX, VX + VW) if px(img, x, y) == WHITE)
check(inside_white == 0, "the viewport covers its whole rect (%d backdrop pixels inside)" % inside_white)
edges = [(VX - 1, VY + 10), (VX + VW, VY + 10), (VX + 10, VY - 1), (VX + 10, VY + VH)]
check(all(px(img, x, y) == WHITE for x, y in edges),
      "nothing drawn outside the rect: %r" % ([px(img, x, y) for x, y in edges],))

# Opacity: half-transparent sky over the white backdrop.
vp.opacity = 0.5
img = shot("half")
c = px(img, VX + VW // 2, VY + 3)
want = tuple(round((s + 255) / 2) for s in SKY)
check(all(abs(a - b) <= 2 for a, b in zip(c, want)), "opacity 0.5 blends with the backdrop: %r ~ %r" % (c, want))
vp.opacity = 1.0

# render_resolution changed after a draw: rebuilt, still renders, still covers the rect.
vp.render_resolution = (128, 96)
img = shot("lowres")
check(px(img, VX + VW // 2, VY + 3) == SKY and is_ground(px(img, VX + VW // 2, VY + VH - 3)),
      "after render_resolution change: sky %r / ground %r" % (px(img, VX + VW // 2, VY + 3), px(img, VX + VW // 2, VY + VH - 3)))
inside_white = sum(1 for y in range(VY, VY + VH, 7) for x in range(VX, VX + VW, 7) if px(img, x, y) == WHITE)
check(inside_white == 0, "after render_resolution change: rect still covered (%d sampled backdrop pixels)" % inside_white)

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
