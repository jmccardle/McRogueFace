"""#732 S2: alpha through the whole frame, headless (hooks build for the frame's raw bytes).

A transparent window's frame is premultiplied RGBA over a (0, 0, 0, 0) clear. Read with
_mcrf_testhooks.window_pixels() (the frame's own bytes, unconverted), each drawing path is held to
the bytes premultiplied "over" gives:
  * an empty scene is all zero; a half-alpha Frame gives (round(c * a / 255), a) exactly; two
    overlapping give the over operator's bytes (to 1: GL blends in 8-bit fixed point);
  * the letterbox bars are zero in fit and center modes (the bars are the clear);
  * a Frame's cache_subtree and clip_children composites, and a pass-through shader on a Frame
    and on a Sprite, give the same bytes as drawing directly;
  * the opacity group, a textured Sprite with alpha, sprite opacity, a Caption (white text:
    r = g = b = a on every pixel), a Viewport3D's background, a GridView over a ColorLayer,
    additive particles, and a scene transition (fade, slide) mid-way;
  * every pixel of every case is valid premultiplied colour (no channel above alpha);
  * Blend::Add over a translucent destination sums premultiplied, clamping at 255;
  * `transparent` changed during a transition: snapshots drawn transparent composite correctly
    on the now-opaque window; snapshots drawn opaque stay opaque until it ends (documented).
Screenshots (automation.screenshot, Window.screenshot) of a transparent window are straight
alpha: the PNG's alpha is the frame's alpha and its colour is round(255 * p / a). An opaque
window's screenshot is the frame's bytes, alpha 255 everywhere, as before.
"""
import os
import sys
import tempfile

import mcrfpy
from mcrfpy import automation
import _mcrf_testhooks as th

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "regression"))
import _png  # noqa: E402

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)
        print("FAIL: " + msg)
    return cond


W, H = 1024, 768   # the headless window's size
w = mcrfpy.window
w.transparent = True


def frame():
    fw, fh, b = th.window_pixels()
    assert (fw, fh) == (W, H), (fw, fh)
    return b


def px(b, x, y):
    i = (y * W + x) * 4
    return tuple(b[i:i + 4])


def premul(c):
    """A straight (r, g, b, a) drawn alone over the clear: exact."""
    r, g, b_, a = c
    return (round(r * a / 255), round(g * a / 255), round(b_ * a / 255), a)


def over(src, dst):
    """Premultiplied src over premultiplied dst, unrounded."""
    k = 1 - src[3] / 255
    return tuple(s + d * k for s, d in zip(src, dst))


def near(got, want, tol=1):
    return all(abs(g - w_) <= tol for g, w_ in zip(got, want))


def invalid(b):
    """Pixels with a colour channel above their alpha: not premultiplied colour."""
    return sum(1 for i in range(0, len(b), 4) if max(b[i], b[i + 1], b[i + 2]) > b[i + 3])


def scene(name):
    s = mcrfpy.Scene(name)
    mcrfpy.current_scene = s
    return s


HALF = (200, 100, 50, 128)
QUARTER = (10, 200, 250, 64)

# -- the clear and a plain Frame ------------------------------------------------------------
scene("empty")
b = frame()
check(b == bytes(W * H * 4), "an empty scene is all zero")

s = scene("frames")
s.children.append(mcrfpy.Frame(pos=(0, 0), size=(100, 100), fill_color=HALF))
s.children.append(mcrfpy.Frame(pos=(50, 50), size=(100, 100), fill_color=QUARTER))
b = frame()
direct = b
check(px(b, 10, 10) == premul(HALF), "half-alpha Frame: %r == %r" % (px(b, 10, 10), premul(HALF)))
want = over(premul(QUARTER), premul(HALF))
check(near(px(b, 75, 75), want), "overlap is premultiplied over: %r ~ %r" % (px(b, 75, 75), want))
check(px(b, 120, 120) == premul(QUARTER), "the second Frame alone: %r" % (px(b, 120, 120),))
check(px(b, 300, 20) == (0, 0, 0, 0), "outside both: nothing")
check(invalid(b) == 0, "frames: every pixel premultiplied")

# -- composites: cache_subtree, clip_children, shader intermediates ----------------------------
s = scene("composites")
# the child inside the parent: a cache is the parent's size and clips what overflows it
outer = mcrfpy.Frame(pos=(0, 0), size=(100, 100), fill_color=HALF)
outer.children.append(mcrfpy.Frame(pos=(50, 50), size=(40, 40), fill_color=QUARTER))
s.children.append(outer)
plain = frame()
outer.cache_subtree = True
check(frame() == plain, "cache_subtree: the cached composite has the direct bytes")
outer.cache_subtree = False
outer.clip_children = True
clipped = frame()
check(clipped == plain, "clip_children: the clipped composite has the direct bytes")
check(invalid(clipped) == 0, "clip_children: every pixel premultiplied")
outer.clip_children = False
PASS = "void main() { mcrf_out = texture(mcrf_texture, mcrf_uv) * mcrf_color; }"
outer.shader = mcrfpy.Shader(PASS)
shaded = frame()
check(px(shaded, 10, 10) == px(plain, 10, 10) and px(shaded, 75, 75) == px(plain, 75, 75),
      "Frame shader intermediate: pass-through gives the direct bytes (%r, %r)"
      % (px(shaded, 10, 10), px(shaded, 75, 75)))
check(invalid(shaded) == 0, "Frame shader: every pixel premultiplied")
outer.shader = None

# -- the opacity group ------------------------------------------------------------------------
s = scene("opacity")
grp = mcrfpy.Frame(pos=(0, 0), size=(100, 100), fill_color=(200, 100, 50, 255))
grp.children.append(mcrfpy.Frame(pos=(50, 50), size=(40, 40), fill_color=(10, 200, 250, 255)))
grp.opacity = 0.5
s.children.append(grp)
b = frame()
o = int(255 * 0.5)
check(near(px(b, 10, 10), premul((200, 100, 50, o))), "opacity group, parent: %r" % (px(b, 10, 10),))
check(near(px(b, 60, 60), premul((10, 200, 250, o))),
      "opacity group, child (the group composited once, not each part): %r" % (px(b, 60, 60),))
check(invalid(b) == 0, "opacity: every pixel premultiplied")

# -- sprites: texture alpha, opacity, a shader -------------------------------------------------
TEX = mcrfpy.Texture.from_bytes(bytes([200, 100, 50, 128, 10, 200, 250, 255,
                                       0, 0, 0, 0, 255, 255, 255, 64]), 2, 2, 2, 2)
s = scene("sprites")
sp = mcrfpy.Sprite(pos=(0, 0), texture=TEX, sprite_index=0, scale=8)
s.children.append(sp)
b = frame()
check(px(b, 4, 4) == premul((200, 100, 50, 128)), "sprite texel alpha 128: %r" % (px(b, 4, 4),))
check(px(b, 12, 4) == (10, 200, 250, 255), "opaque texel: %r" % (px(b, 12, 4),))
check(px(b, 4, 12) == (0, 0, 0, 0), "transparent texel: nothing")
check(px(b, 12, 12) == premul((255, 255, 255, 64)), "white texel alpha 64: %r" % (px(b, 12, 12),))
sprite_plain = b
sp.shader = mcrfpy.Shader(PASS)
check(frame() == sprite_plain, "Sprite shader intermediate: pass-through gives the direct bytes")
sp.shader = None
sp.opacity = 0.5
b = frame()
check(near(px(b, 12, 4), premul((10, 200, 250, o))), "sprite opacity: %r" % (px(b, 12, 4),))
check(invalid(b) == 0, "sprites: every pixel premultiplied")

# -- text ---------------------------------------------------------------------------------------
s = scene("text")
s.children.append(mcrfpy.Caption(text="Alpha Wg", pos=(4, 4), fill_color=(255, 255, 255)))
b = frame()
alphas = [b[i + 3] for i in range(0, len(b), 4)]
check(any(0 < a < 255 for a in alphas) and 255 in alphas, "Caption: antialiased edges and solid strokes")
check(all(b[i] == b[i + 1] == b[i + 2] == b[i + 3] for i in range(0, len(b), 4)),
      "white Caption: r = g = b = a on every pixel (coverage premultiplied)")

# -- Viewport3D's blit -----------------------------------------------------------------------------
s = scene("vp3d")
s.children.append(mcrfpy.Viewport3D(pos=(0, 0), size=(100, 100), bg_color=(30, 30, 60, 128)))
b = frame()
check(px(b, 50, 50) == premul((30, 30, 60, 128)), "Viewport3D background: %r" % (px(b, 50, 50),))
check(px(b, 150, 50) == (0, 0, 0, 0), "beside the viewport: nothing")
check(invalid(b) == 0, "Viewport3D: every pixel premultiplied")

# -- a GridView over a ColorLayer ----------------------------------------------------------------
s = scene("grid")
layer = mcrfpy.ColorLayer(name="tint", z_index=-1)
g = mcrfpy.Grid(grid_size=(4, 4), pos=(0, 0), size=(64, 64), texture=mcrfpy.default_texture,
                layers=[layer], fill_color=(0, 0, 0, 0))
s.children.append(g)
layer.fill(HALF)
b = frame()
check(near(px(b, 10, 10), premul(HALF)), "GridView over a half-alpha ColorLayer: %r" % (px(b, 10, 10),))
check(px(b, 100, 100) == (0, 0, 0, 0), "outside the grid: nothing")
check(invalid(b) == 0, "grid: every pixel premultiplied")

# -- Blend::Add ----------------------------------------------------------------------------------
s = scene("add")
e = mcrfpy.ParticleEmitter(pos=(40, 30), rate=0, lifetime=100.0, size_start=20, size_end=20,
                           color_start=(255, 0, 0, 128), color_end=(255, 0, 0, 128), seed=1, blend="add")
s.children.append(e)
e.burst(1)
b = frame()
check(px(b, 40, 30) == premul((255, 0, 0, 128)), "additive particle over nothing: %r" % (px(b, 40, 30),))

# Add over a translucent destination, and a sum that clamps alpha (and colour) at 255
s = scene("add_over")
s.children.append(mcrfpy.Frame(pos=(0, 0), size=(100, 100), fill_color=QUARTER))
s.children.append(mcrfpy.Frame(pos=(200, 0), size=(100, 100), fill_color=HALF))
for x0, alpha in ((40, 128), (240, 200)):
    em = mcrfpy.ParticleEmitter(pos=(x0, 30), rate=0, lifetime=100.0, size_start=20, size_end=20,
                                color_start=(255, 0, 0, alpha), color_end=(255, 0, 0, alpha),
                                seed=1, blend="add")
    s.children.append(em)
    em.burst(1)
b = frame()
want = tuple(min(255, p_ + q) for p_, q in zip(premul((255, 0, 0, 128)), premul(QUARTER)))
check(near(px(b, 40, 30), want), "Add over a translucent Frame sums premultiplied: %r ~ %r" % (px(b, 40, 30), want))
check(px(b, 240, 30) == (255, 50, 25, 255),
      "Add whose sum passes 255 clamps colour and alpha: %r" % (px(b, 240, 30),))
check(invalid(b) == 0, "add over: every pixel premultiplied")

# -- letterbox bars --------------------------------------------------------------------------------
w.game_resolution = (512, 512)
s = scene("letterbox")
s.children.append(mcrfpy.Frame(pos=(0, 0), size=(512, 512), fill_color=(0, 255, 0)))
for mode in ("fit", "center"):
    w.scaling_mode = mode
    b = frame()
    check(px(b, 2, 2) == (0, 0, 0, 0) and px(b, W - 3, H - 3) == (0, 0, 0, 0),
          "%s: the letterbox bars are the transparent clear" % mode)
    check(px(b, W // 2, H // 2) == (0, 255, 0, 255), "%s: the game view is drawn" % mode)
w.scaling_mode = "fit"
w.game_resolution = (W, H)

# -- scene transitions -----------------------------------------------------------------------------
a_scene = mcrfpy.Scene("trans_a")
a_scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(100, 100), fill_color=HALF))
b_scene = mcrfpy.Scene("trans_b")
b_scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(100, 100), fill_color=(10, 200, 250, 255)))
a_scene.activate()
b_scene.activate(mcrfpy.Transition.FADE, 1.0)
mcrfpy.step(0.5)
b = frame()
k = int(255 * 0.5) / 255   # eased progress 0.5, as the sprite colour's alpha byte
want = over(tuple(c * k for c in (10, 200, 250, 255)), tuple(c * (1 - k) for c in premul(HALF)))
check(near(px(b, 10, 10), want), "fade mid-way: snapshots composited premultiplied: %r ~ %r"
      % (px(b, 10, 10), want))
check(px(b, 150, 150) == (0, 0, 0, 0), "fade: outside both scenes' content, nothing")
check(invalid(b) == 0, "fade: every pixel premultiplied")
mcrfpy.step(1.0)
check(mcrfpy.current_scene is b_scene, "the fade completed")
a_scene.activate(mcrfpy.Transition.SLIDE_RIGHT, 1.0)
mcrfpy.step(0.5)
b = frame()
# SLIDE_RIGHT: the old scene (trans_b) moves right by half the width; the new one comes from the left
check(px(b, W // 2 + 10, 10) == (10, 200, 250, 255),
      "slide after a fade: the outgoing scene is drawn whole (%r)" % (px(b, W // 2 + 10, 10),))
check(px(b, 10, 10) == (0, 0, 0, 0), "slide: the incoming scene's empty part is nothing")
mcrfpy.step(1.0)

# -- transparent changed while a transition runs ----------------------------------------------------
# The snapshots keep the clear they were drawn with (SceneTransition::start records it).
# Transparent -> opaque: premultiplied snapshots composited premultiplied over the black clear,
# which gives the snapshot's own colour (straight alpha would apply its alpha twice).
b_scene.activate()
mcrfpy.step(0.016)
a_scene.activate(mcrfpy.Transition.SLIDE_LEFT, 1.0)      # trans_a (half-alpha Frame) comes in
w.transparent = False
mcrfpy.step(0.5)
b = frame()
check(px(b, W // 2 + 10, 10) == (100, 50, 25, 255),
      "made opaque mid-slide: the snapshot's premultiplied colour over black, not (50, 25, 13): %r"
      % (px(b, W // 2 + 10, 10),))
check(all(a == 255 for a in b[3::4]), "made opaque mid-slide: the frame is opaque")
mcrfpy.step(1.0)
# Opaque -> transparent: the snapshots were drawn over black and stay as drawn (docs/windows.md)
b_scene.activate(mcrfpy.Transition.SLIDE_LEFT, 1.0)
w.transparent = True
mcrfpy.step(0.5)
b = frame()
check(all(a == 255 for a in b[3::4]) and px(b, 500, 500) == (0, 0, 0, 255),
      "made transparent mid-slide: the snapshots stay opaque, black where clear, until it ends "
      "(documented): %r" % (px(b, 500, 500),))
mcrfpy.step(1.0)
check(px(frame(), 500, 500) == (0, 0, 0, 0), "after the transition, the window is transparent")

# -- screenshots: straight alpha -----------------------------------------------------------------
s = scene("shots")
s.children.append(mcrfpy.Frame(pos=(0, 0), size=(100, 100), fill_color=HALF))
s.children.append(mcrfpy.Frame(pos=(50, 50), size=(100, 100), fill_color=QUARTER))
s.children.append(mcrfpy.Caption(text="Alpha", pos=(110, 10), fill_color=(255, 255, 0)))
raw = frame()


def straight(p):
    a = p[3]
    if a == 0:
        return (0, 0, 0, 0)
    return tuple(min(255, (c * 255 + a // 2) // a) for c in p[:3]) + (a,)


want_straight = b"".join(bytes(straight(raw[i:i + 4])) for i in range(0, len(raw), 4))
tmp = tempfile.mkdtemp(prefix="mcrf_alpha_")
path = os.path.join(tmp, "shot.png")
check(automation.screenshot(path) is True, "automation.screenshot wrote the PNG")
pw, ph, ch, data = _png.read_png(path)
check((pw, ph, ch) == (W, H, 4), "the PNG is RGBA at the window's size (%r)" % ((pw, ph, ch),))
check(bytes(data[3::4]) == bytes(raw[3::4]), "the PNG's alpha is the frame's alpha")
check(bytes(data) == want_straight, "the PNG's colour is the frame's unpremultiplied: round(255 p / a)")
check(px(data, 10, 10) == (199, 100, 50, 128), "half-alpha Frame in the PNG: %r" % (px(data, 10, 10),))
check(w.screenshot() == want_straight, "Window.screenshot() bytes are straight alpha too")

# -- an opaque window: unchanged ------------------------------------------------------------------
w.transparent = False
raw = frame()
check(all(a == 255 for a in raw[3::4]), "opaque window: alpha 255 everywhere")
check(px(raw, 200, 150) == (0, 0, 0, 255), "opaque window: cleared black")
check(w.screenshot() == raw, "opaque window: the screenshot is the frame's bytes")

if failures:
    print("%d FAILURE(S)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
