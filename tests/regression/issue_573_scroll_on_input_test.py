"""#573 TerminalLayer.scroll_on_input: input snaps a scrolled-back viewport to the live screen."""
import os
import sys

import mcrfpy

errors = []


def test(name, cond, msg=""):
    if cond:
        print(f"  PASS: {name}")
    else:
        errors.append(name)
        print(f"  FAIL: {name} {msg}")


FONTS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "fonts")
FONT = mcrfpy.Font(os.path.join(FONTS, "DejaVuSansMono-Bold.ttf"))
TEX = mcrfpy.Texture.from_font(FONT, 16)


def scrolled(modes=b"", **kw):
    out = []
    t = mcrfpy.TerminalLayer(texture=TEX, grid_size=(10, 3), scrollback=100, on_output=out.append, **kw)
    t.write(modes + b"\r\n".join(b"line%d" % i for i in range(10)))
    t.scroll(3)
    assert t.scroll_offset == 3
    return t


K = mcrfpy.Key
S = mcrfpy.InputState
B = mcrfpy.MouseButton

t = scrolled()
test("default True", t.scroll_on_input is True)
t.scroll_on_input = False
test("settable", t.scroll_on_input is False)
raises = False
try:
    del t.scroll_on_input
except (TypeError, AttributeError):
    raises = True
test("not deletable", raises)

def case(name, act, snaps, modes=b""):
    t = scrolled(modes)
    act(t)
    test(name, t.scroll_offset == (0 if snaps else 3), f"offset {t.scroll_offset}")
    t2 = scrolled(modes); t2.scroll_on_input = False
    act(t2)
    test(name + " (disabled)", t2.scroll_offset == 3, f"offset {t2.scroll_offset}")

case("key press", lambda t: t.key(K.UP, S.PRESSED), True)
case("key repeated", lambda t: t.key(K.UP, S.REPEATED), True)
case("key release", lambda t: t.key(K.UP, S.RELEASED), False)
case("text", lambda t: t.text("a"), True)
case("mouse press, reporting off", lambda t: t.mouse((1, 1), B.LEFT, S.PRESSED), False)
REPORT = b"\x1b[?1000h\x1b[?1006h"
case("mouse press, reporting on", lambda t: t.mouse((1, 1), B.LEFT, S.PRESSED), True, REPORT)
case("mouse release, reporting on", lambda t: t.mouse((1, 1), B.LEFT, S.RELEASED), False, REPORT)
case("wheel, reporting on", lambda t: t.mouse((1, 1), B.SCROLL_UP), False, REPORT)
case("wheel, reporting off", lambda t: t.mouse((1, 1), B.SCROLL_UP), False)
case("focus, reporting on", lambda t: t.focus(True), False, b"\x1b[?1004h")
case("modifier LEFT_SHIFT", lambda t: t.key(K.LEFT_SHIFT, S.PRESSED), False)
case("modifier LEFT_CONTROL", lambda t: t.key(K.LEFT_CONTROL, S.PRESSED), False)
case("mouse release", lambda t: t.mouse((1, 1), B.LEFT, S.RELEASED), False)
case("mouse motion", lambda t: t.mouse((1, 1)), False)
case("paste", lambda t: t.paste("hi"), True)
case("print (layer write)", lambda t: t.print("x"), False)
case("move (layer write)", lambda t: t.move((0, 0)), False)
case("clear (layer write)", lambda t: t.clear(), False)

t = scrolled()
t.key(K.A, S.PRESSED)
test("bare printable key() sends nothing, no snap", t.scroll_offset == 3, f"{t.scroll_offset}")
t.text("a")
test("text() after it snaps", t.scroll_offset == 0)

t = scrolled(); t.scroll(1)
test("scroll() never snaps", t.scroll_offset == 4)
t.scroll_offset = 2
test("scroll_offset setter never snaps", t.scroll_offset == 2)

print("PASS" if not errors else f"FAIL: {errors}")
sys.exit(1 if errors else 0)
