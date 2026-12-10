"""Regression test for #563 - shader paths applied alpha and opacity twice; uncached Frame
opacity did not reach children.

The shader contract (decided 2026-12-07, option (a)): a user shader samples PREMULTIPLIED
colour, receives gl_Color = (o, o, o, o) for the drawable's opacity o, and returns premultiplied
colour, which the engine composites once (One, OneMinusSrcAlpha). The idiomatic shader is
`gl_FragColor = texture2D(texture, uv) * gl_Color;`. A shader that ignores gl_Color does not
apply opacity: opacity is the shader's job, as tint is.

Measured on master over a blue background (the issue's table):
  Frame, opaque white, opacity 0.5, shader `tex * gl_Color`        (31, 31, 223)  want (127, 127, 255)
  Frame, white @128, opacity 1, shader that ignores gl_Color       (64, 64, 191)  want (128, 128, 255)
  Transparent Frame, opacity 0.5, solid white child, uncached      (255, 255, 255) want (127, 127, 255)
  Same, cache_subtree                                              (127, 127, 255) (control)

The same rule holds for Sprite, Caption and GridView shaders, each checked against the same
drawable with no shader.
"""
import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _png  # noqa: E402
import mcrfpy  # noqa: E402
from mcrfpy import automation  # noqa: E402

CROP = (640, 200)
TMPDIR = tempfile.mkdtemp(prefix="mcrf563_")
failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def px(img, x, y):
    w, h, ch, data = img
    assert x < w and y < h
    i = (y * w + x) * ch
    return tuple(data[i:i + 3])


def near(a, b, tol=2):
    return all(abs(p - q) <= tol for p, q in zip(a, b))


BLUE = (0, 0, 255)
HALF = (127, 127, 255)      # white at 0.5 over blue (opacity 0.5 -> 127 or 128)
HALF128 = (128, 128, 255)   # white @128 over blue

TINTED = """
uniform sampler2D texture;
void main() {
    gl_FragColor = texture2D(texture, gl_TexCoord[0].xy) * gl_Color;
}
"""
PASSTHROUGH = """
uniform sampler2D texture;
void main() {
    gl_FragColor = texture2D(texture, gl_TexCoord[0].xy);
}
"""

# 2 sprites of 16x16: 0 opaque white, 1 white @128
data = bytearray()
for y in range(16):
    data += bytes((255, 255, 255, 255)) * 16
    data += bytes((255, 255, 255, 128)) * 16
tex = mcrfpy.Texture.from_bytes(bytes(data), 32, 16, 16, 16, name="<issue563>")

scene = mcrfpy.Scene("s563")
scene.activate()
scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(640, 200), fill_color=mcrfpy.Color(*BLUE)))

tinted = mcrfpy.Shader(TINTED)
passthrough = mcrfpy.Shader(PASSTHROUGH)


def add(d, shader=None):
    if shader is not None:
        d.shader = shader
    scene.children.append(d)
    return d

# --- row y=10: Frames -------------------------------------------------------------------
# A: opaque white, opacity 0.5, tinted shader
add(mcrfpy.Frame(pos=(10, 10), size=(30, 30), fill_color=(255, 255, 255), opacity=0.5), shader=tinted)
# B: white @128, opacity 1, passthrough shader (translucent content: alpha once)
add(mcrfpy.Frame(pos=(50, 10), size=(30, 30), fill_color=(255, 255, 255, 128)), shader=passthrough)
# C: transparent Frame, opacity 0.5, solid white child, uncached
c = mcrfpy.Frame(pos=(90, 10), size=(30, 30), fill_color=(0, 0, 0, 0), opacity=0.5)
c.children.append(mcrfpy.Frame(pos=(0, 0), size=(30, 30), fill_color=(255, 255, 255)))
add(c)
# D: the same, cache_subtree (the control)
d = mcrfpy.Frame(pos=(130, 10), size=(30, 30), fill_color=(0, 0, 0, 0), opacity=0.5, cache_subtree=True)
d.children.append(mcrfpy.Frame(pos=(0, 0), size=(30, 30), fill_color=(255, 255, 255)))
add(d)
# E: the same, uncached, with a child that hangs outside the frame: it is not clipped
e = mcrfpy.Frame(pos=(170, 10), size=(20, 20), fill_color=(0, 0, 0, 0), opacity=0.5)
e.children.append(mcrfpy.Frame(pos=(10, 10), size=(30, 30), fill_color=(255, 255, 255)))
add(e)
# F: uncached, two overlapping opaque children: group opacity (the overlap is not darker/brighter)
f = mcrfpy.Frame(pos=(220, 10), size=(40, 30), fill_color=(0, 0, 0, 0), opacity=0.5)
f.children.append(mcrfpy.Frame(pos=(0, 0), size=(30, 30), fill_color=(255, 255, 255)))
f.children.append(mcrfpy.Frame(pos=(10, 0), size=(30, 30), fill_color=(255, 255, 255)))
add(f)
# G: nested opacity, uncached: 0.5 * 0.5 -> white at 0.25
g = mcrfpy.Frame(pos=(270, 10), size=(30, 30), fill_color=(0, 0, 0, 0), opacity=0.5)
g_in = mcrfpy.Frame(pos=(0, 0), size=(30, 30), fill_color=(0, 0, 0, 0), opacity=0.5)
g_in.children.append(mcrfpy.Frame(pos=(0, 0), size=(30, 30), fill_color=(255, 255, 255)))
g.children.append(g_in)
add(g)

# --- row y=60: Sprites --------------------------------------------------------------------
add(mcrfpy.Sprite(pos=(10, 60), texture=tex, sprite_index=0, opacity=0.5), shader=tinted)
add(mcrfpy.Sprite(pos=(50, 60), texture=tex, sprite_index=1), shader=passthrough)
add(mcrfpy.Sprite(pos=(90, 60), texture=tex, sprite_index=1, opacity=0.5), shader=tinted)
add(mcrfpy.Sprite(pos=(130, 60), texture=tex, sprite_index=1, opacity=0.5))  # no shader: ground truth

# --- row y=100: Grids (a TileLayer of white) -----------------------------------------------
def grid_at(x, sprite, **kw):
    shader = kw.pop("shader", None)
    gr = mcrfpy.Grid(grid_size=(1, 1), texture=tex, pos=(x, 100), size=(16, 16), **kw)
    gr.fill_color = mcrfpy.Color(0, 0, 0, 0)
    gr.layers[0].set((0, 0), sprite)
    return add(gr, shader)

grid_at(10, 0, opacity=0.5, shader=tinted)
grid_at(50, 1, shader=passthrough)
grid_at(90, 0, opacity=0.5)  # no shader: ground truth for the first

# --- row y=140: Captions -------------------------------------------------------------------
# A filled block glyph, large: its interior is solid fill colour.
def cap_at(x, **kw):
    shader = kw.pop("shader", None)
    cp = mcrfpy.Caption(text="█", pos=(x, 130), font_size=48, fill_color=(255, 255, 255), **kw)
    return add(cp, shader)

cap_a = cap_at(10, opacity=0.5, shader=tinted)
cap_b = cap_at(60, opacity=0.5)  # no shader: ground truth

path = os.path.join(TMPDIR, "s563.png")
automation.screenshot(path)
img = _png.read_png(path, *CROP)

print("Frames")
check(near(px(img, 25, 25), HALF), "opaque Frame, opacity 0.5, tex*gl_Color: %s, want %s" % (px(img, 25, 25), HALF))
check(near(px(img, 65, 25), HALF128), "Frame white@128, passthrough shader: %s, want %s" % (px(img, 65, 25), HALF128))
check(near(px(img, 105, 25), HALF), "uncached Frame opacity reaches its child: %s, want %s" % (px(img, 105, 25), HALF))
check(near(px(img, 145, 25), HALF), "cache_subtree Frame opacity (control): %s, want %s" % (px(img, 145, 25), HALF))
check(px(img, 105, 25) == px(img, 145, 25), "uncached and cached frames read the same: %s vs %s" % (px(img, 105, 25), px(img, 145, 25)))
check(near(px(img, 195, 35), HALF), "uncached: a child outside the frame is drawn, at the frame's opacity: %s" % (px(img, 195, 35),))
check(near(px(img, 225, 25), HALF) and near(px(img, 245, 25), HALF) and near(px(img, 255, 25), HALF),
      "uncached: overlapping children get group opacity: %s %s %s" % (px(img, 225, 25), px(img, 245, 25), px(img, 255, 25)))
check(near(px(img, 285, 25), (63, 63, 255), tol=3), "uncached nested opacity multiplies: %s, want ~(63, 63, 255)" % (px(img, 285, 25),))

print("Sprites")
check(near(px(img, 18, 68), HALF), "Sprite opaque, opacity 0.5, tex*gl_Color: %s, want %s" % (px(img, 18, 68), HALF))
check(near(px(img, 58, 68), HALF128), "Sprite white@128, passthrough: %s, want %s" % (px(img, 58, 68), HALF128))
check(near(px(img, 98, 68), px(img, 138, 68)),
      "Sprite white@128, opacity 0.5, tex*gl_Color equals no shader: %s vs %s" % (px(img, 98, 68), px(img, 138, 68)))

print("Grids")
check(near(px(img, 18, 108), px(img, 98, 108)),
      "Grid opacity 0.5, tex*gl_Color equals no shader: %s vs %s" % (px(img, 18, 108), px(img, 98, 108)))
check(near(px(img, 18, 108), HALF), "Grid opacity 0.5 reads %s, want %s" % (px(img, 18, 108), HALF))
check(near(px(img, 58, 108), HALF128), "Grid white@128 tile, passthrough: %s, want %s" % (px(img, 58, 108), HALF128))

print("Captions")
# the centre of the glyph's box
ba, bb = cap_a.bounds, cap_b.bounds
pa = (int(ba[0].x + ba[1].x / 2), int(ba[0].y + ba[1].y / 2))
pb = (int(bb[0].x + bb[1].x / 2), int(bb[0].y + bb[1].y / 2))
check(near(px(img, *pb), HALF), "Caption opacity 0.5, no shader (ground truth): %s at %s" % (px(img, *pb), pb))
check(near(px(img, *pa), px(img, *pb)),
      "Caption opacity 0.5, tex*gl_Color equals no shader: %s vs %s" % (px(img, *pa), px(img, *pb)))

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
