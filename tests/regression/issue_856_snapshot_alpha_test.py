"""#856: Sprite(snapshot=) kept the render target's premultiplied colour as straight alpha, so
translucent content drew too dark. A snapshot's pixels are straight alpha, and drawn where the
Frame was it gives the Frame's own pixels, within rounding."""
import sys

import mcrfpy

W, H = 48, 8
CELL = 8


def content():
    """One 8x8 patch per case, in a transparent Frame."""
    f = mcrfpy.Frame(pos=(0, 0), size=(W, H), fill_color=(0, 0, 0, 0))
    def patch(i, color, **kw):
        p = mcrfpy.Frame(pos=(i * CELL, 0), size=(CELL, CELL), fill_color=color, **kw)
        f.children.append(p)
        return p
    patch(0, (200, 100, 40, 64))                                  # translucent
    patch(1, (200, 100, 40, 255))                                 # opaque
    patch(2, (200, 100, 40, 0))                                   # fully transparent
    patch(3, (200, 100, 40, 255), opacity=0.5)                    # a child's opacity
    patch(4, (0, 0, 255, 128)).children.append(                   # translucent over translucent
        mcrfpy.Frame(size=(CELL, CELL), fill_color=(255, 0, 0, 128)))
    patch(5, (255, 255, 255, 200))
    return f


def centres(data, width):
    return [tuple(data[(4 * width + i * CELL + 4) * 4:][:4]) for i in range(W // CELL)]


def drawn(drawable, background):
    scene = mcrfpy.Scene("s")
    scene.children.append(mcrfpy.Frame(size=(1024, 768), fill_color=background))
    scene.children.append(drawable)
    mcrfpy.current_scene = scene
    return centres(mcrfpy.window.screenshot(), int(mcrfpy.window.game_resolution[0]))


def close(a, b, tolerance):
    return all(abs(x - y) <= tolerance for p, q in zip(a, b, strict=True)
               for x, y in zip(p, q, strict=True))


# The pixels are straight alpha.
px = centres(mcrfpy.Sprite(snapshot=content()).texture.pixels(), W)
assert close(px[:1], [(200, 100, 40, 64)], 2), px[0]
assert px[1] == (200, 100, 40, 255), px[1]
assert px[2] == (0, 0, 0, 0), px[2]
assert close(px[3:4], [(200, 100, 40, 128)], 2), px[3]
assert close(px[5:6], [(255, 255, 255, 200)], 1), px[5]

# Drawn, a snapshot is the Frame it was taken from, on any background, faded or not.
for opacity in (1.0, 0.5):
    for background in ((0, 0, 0), (100, 100, 100), (255, 255, 255), (20, 180, 90)):
        live = content()
        live.opacity = opacity
        want = drawn(live, background)
        got = drawn(mcrfpy.Sprite(snapshot=live), background)
        assert close(want, got, 2), (opacity, background, want, got)

print("PASS")
sys.exit(0)
