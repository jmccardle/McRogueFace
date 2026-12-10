"""#583: an untextured draw just before a Viewport3D must not break later textured draws.

SFML 2.6's popGLStates restores the real GL_TEXTURE_COORD_ARRAY state but not SFML's
cache of it. When the draw before Viewport3D::render was untextured (a Frame), the array
came back disabled while the cache said enabled, so every later textured draw -- the
viewport's own blit included -- sampled one texel: the viewport showed only one colour
and atlas sprites drew the atlas's top-left texel. The fix is the resetGLStates() after
popGLStates in Viewport3D::render; this test fails with that line removed.

Checked in one screenshot: a full-window Frame, then the viewport (a grey voxel floor,
two billboards), then two sprites from a red|blue atlas.
"""
import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _png  # noqa: E402
import mcrfpy  # noqa: E402
from mcrfpy import automation  # noqa: E402

failures = []
TMP = tempfile.mkdtemp(prefix="mcrf583_")
RED, BLUE = (220, 30, 30), (30, 60, 220)
BG = (128, 128, 128)


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def atlas_bytes(w, h, tile, colors):
    out = bytearray()
    for y in range(h):
        for x in range(w):
            out += bytes(colors[(y // tile) * (w // tile) + (x // tile)] + (255,))
    return bytes(out)


# A 32x16 atlas: cell 0 red, cell 1 blue. Its texel (0, 0) is red, so the bug draws
# both sprites red.
atlas = mcrfpy.Texture.from_bytes(atlas_bytes(32, 16, 16, [RED, BLUE]), 32, 16, 16, 16, name="i583")

scene = mcrfpy.Scene("i583")
# The trigger: an untextured draw immediately before the viewport.
scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=mcrfpy.Color(0, 0, 0)))
vp = mcrfpy.Viewport3D(pos=(0, 0), size=(1024, 512), render_resolution=(512, 256), fov=50.0,
                       bg_color=mcrfpy.Color(*BG))
scene.children.append(vp)
vp.set_grid_size(16, 4)
vox = mcrfpy.VoxelGrid((16, 1, 4), 1.0)
floor = vox.add_material("floor", mcrfpy.Color(90, 90, 90))
vox.fill_box((0, 0, 0), (15, 0, 3), floor)
vp.add_voxel_layer(vox, z_index=0)
vp.camera_pos = (8.0, 2.0, 10.0)
vp.camera_target = (8.0, 2.0, 2.0)
for idx, x in ((0, 4.0), (1, 12.0)):
    vp.add_billboard(mcrfpy.Billboard(texture=atlas, sprite_index=idx, scale=3.0,
                                      facing="camera", pos=(x, 2.5, 2.0)))
s0 = mcrfpy.Sprite(pos=(300, 580), texture=atlas, sprite_index=0, scale=6.0)
s1 = mcrfpy.Sprite(pos=(600, 580), texture=atlas, sprite_index=1, scale=6.0)
scene.children.append(s0)
scene.children.append(s1)
scene.activate()


def shot(name):
    path = os.path.join(TMP, name + ".png")
    check(automation.screenshot(path) is True, "screenshot %s" % name)
    return _png.read_png(path)


def px(img, x, y):
    w, h, ch, p = img
    i = (y * w + x) * ch
    return tuple(p[i:i + 3])


def colours(img, x0, y0, x1, y1, step=4):
    return {px(img, x, y) for y in range(y0, y1, step) for x in range(x0, x1, step)}


img = shot("frame0")
vp_colours = colours(img, 0, 0, 1024, 512)
check(len(vp_colours) > 3,
      "the viewport shows its scene, not one texel (%d distinct colours)" % len(vp_colours))
check(any(c[2] > c[0] + 80 for c in vp_colours),
      "the blue billboard is visible in the viewport")
check(px(img, 348, 628) == RED, "sprite 0 draws atlas cell 0 (red): %r" % (px(img, 348, 628),))
check(px(img, 648, 628) == BLUE, "sprite 1 draws atlas cell 1 (blue): %r" % (px(img, 648, 628),))

# The texture coordinates stay right on the next frame too: swap the cells.
s0.sprite_index, s1.sprite_index = 1, 0
img = shot("frame1")
check(px(img, 348, 628) == BLUE, "after the swap sprite 0 is blue: %r" % (px(img, 348, 628),))
check(px(img, 648, 628) == RED, "after the swap sprite 1 is red: %r" % (px(img, 648, 628),))
check(len(colours(img, 0, 0, 1024, 512)) > 3, "the viewport still shows its scene on frame 1")

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
