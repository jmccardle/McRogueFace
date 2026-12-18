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


OUTS = {}


def scrolled(modes=b"", **kw):
    out = []
    t = mcrfpy.TerminalLayer(texture=TEX, grid_size=(10, 3), scrollback=100, on_output=out.append, **kw)
    t.write(modes + b"\r\n".join(b"line%d" % i for i in range(10)))
    t.scroll_history(3)
    assert t.scroll_offset == 3
    out.clear()   # replies to the setup are not what is under test
    OUTS[id(t)] = out
    return t


def sent(t):
    """Bytes delivered to on_output since the last call."""
    out = OUTS[id(t)]
    b = b"".join(x if isinstance(x, bytes) else x.encode() for x in out)
    out.clear()
    return b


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
case("mouse release, reporting on", lambda t: t.mouse((1, 1), B.LEFT, S.RELEASED), False, REPORT)
case("wheel, reporting on", lambda t: t.scroll((1, 1), (0, 1)), False, REPORT)
case("wheel, reporting off", lambda t: t.scroll((1, 1), (0, 1)), False)
case("focus, reporting on", lambda t: t.focus(True), False, b"\x1b[?1004h")
case("modifier LEFT_SHIFT", lambda t: t.key(K.LEFT_SHIFT, S.PRESSED), False)
case("modifier LEFT_CONTROL", lambda t: t.key(K.LEFT_CONTROL, S.PRESSED), False)
case("mouse release", lambda t: t.mouse((1, 1), B.LEFT, S.RELEASED), False)
case("mouse motion", lambda t: t.mouse((1, 1)), False)
case("paste", lambda t: t.paste("hi"), True)
case("print (layer write)", lambda t: t.print("x"), False)
case("move (layer write)", lambda t: t.move((0, 0)), False)
case("clear (layer write)", lambda t: t.clear(), False)
case("set (layer write)", lambda t: t.set((0, 0), 65), False)
case("fill (layer write)", lambda t: t.fill(65), False)
case("fill_rect (layer write)", lambda t: t.fill_rect((0, 0), (2, 2), 65), False)
case("apply_threshold (layer write)", lambda t: t.apply_threshold(mcrfpy.HeightMap((10, 3)), (0.0, 1.0), 65), False)

# --- mouse press with reporting on, scrolled back: swallowed (no bytes, no snap) -------------
print("--- swallow ---")
DRAG = b"\x1b[?1002h\x1b[?1006h"
t = scrolled(REPORT)
t.mouse((1, 1), B.LEFT, S.PRESSED)
test("press swallowed: no bytes", sent(t) == b"")
test("press swallowed: no snap", t.scroll_offset == 3, f"{t.scroll_offset}")
t.mouse((2, 1), B.LEFT)   # motion with the button held
test("drag motion swallowed", sent(t) == b"" and t.scroll_offset == 3)
t.mouse((2, 1), B.LEFT, S.RELEASED)
test("paired release swallowed", sent(t) == b"" and t.scroll_offset == 3)
t.scroll_offset = 0
t.mouse((1, 1), B.LEFT, S.PRESSED)
b = sent(t)
test("new press at live is reported", b.startswith(b"\x1b[<0;") and b.endswith(b"M"), repr(b))

t = scrolled(REPORT)
t.scroll((1, 1), (0, 1))
test("wheel is reported, no snap", sent(t) != b"" and t.scroll_offset == 3)
t = scrolled(b"")
t.mouse((1, 1), B.LEFT, S.PRESSED)
test("reporting off: no bytes, no snap", sent(t) == b"" and t.scroll_offset == 3)

t = scrolled(REPORT); t.scroll_on_input = False
t.mouse((1, 1), B.LEFT, S.PRESSED)
b = sent(t)
test("scroll_on_input=False: press reported, no snap", b.startswith(b"\x1b[<0;") and t.scroll_offset == 3, repr(b))
t.mouse((1, 1), B.LEFT, S.RELEASED)
test("scroll_on_input=False: release reported", sent(t).endswith(b"m"))

# the full sequence: swallowed press, text snaps, drag and release still swallowed, then live press
t = scrolled(DRAG)
t.mouse((1, 1), B.LEFT, S.PRESSED)
test("seq 1: press swallowed", sent(t) == b"" and t.scroll_offset == 3)
t.text("a")
test("seq 2: text sends 'a' and snaps", sent(t) == b"a" and t.scroll_offset == 0, f"{t.scroll_offset}")
t.mouse((2, 1), B.LEFT)   # motion with the button held
test("seq 3: drag motion at live swallowed", sent(t) == b"")
t.mouse((2, 1), B.LEFT, S.RELEASED)
test("seq 4: release at live swallowed", sent(t) == b"")
t.mouse((1, 1), B.LEFT, S.PRESSED)
b = sent(t)
test("seq 5: new press at live reported", b.startswith(b"\x1b[<0;") and b.endswith(b"M"), repr(b))
t.mouse((2, 1), B.LEFT)   # motion with the button held
b = sent(t)
test("seq 6: later drag is reported again", b.startswith(b"\x1b[<32;"), repr(b))

# --- kitty keyboard protocol: modifiers and releases send bytes, and still do not snap -------
print("--- kitty keyboard ---")
KITTY_ALL = b"\x1b[>9u"      # disambiguate + report all keys as escape codes (modifiers too)
for name in ("LEFT_SHIFT", "RIGHT_SHIFT", "LEFT_CONTROL", "RIGHT_CONTROL",
             "LEFT_ALT", "RIGHT_ALT", "LEFT_SYSTEM", "RIGHT_SYSTEM"):
    key = getattr(K, name, None)
    if key is None:
        test(f"kitty: Key.{name} exists", False)
        continue
    for st in (S.PRESSED, S.REPEATED):
        t = scrolled(KITTY_ALL)
        t.key(key, st)
        b = sent(t)
        test(f"kitty: {name} {st.name} sends bytes", b != b"", repr(b))
        test(f"kitty: {name} {st.name} does not snap", t.scroll_offset == 3, f"offset {t.scroll_offset}")
t = scrolled(KITTY_ALL)
t.key(K.UP, S.PRESSED)
test("kitty: non-modifier key still snaps", sent(t) != b"" and t.scroll_offset == 0, f"{t.scroll_offset}")

KITTY_EVENTS = b"\x1b[>3u"   # disambiguate + report event types: releases send bytes
t = scrolled(KITTY_EVENTS)
t.key(K.UP, S.RELEASED)
b = sent(t)
test("kitty: release sends bytes", b != b"", repr(b))
test("kitty: release does not snap", t.scroll_offset == 3, f"offset {t.scroll_offset}")

# --- a swallowed press whose release never arrives does not wedge the mouse ------------------
print("--- lost release ---")
ANY = b"\x1b[?1003h\x1b[?1006h"
t = scrolled(ANY)
t.mouse((1, 1), B.LEFT, S.PRESSED)                 # swallowed; its release is lost
test("lost: press swallowed", sent(t) == b"" and t.scroll_offset == 3)
t.scroll_offset = 0
t.mouse((1, 1), B.LEFT, S.PRESSED)                 # a new press of it at live: the release was lost
b = sent(t)
test("lost: new press of the same button at live is reported", b.startswith(b"\x1b[<0;") and b.endswith(b"M"), repr(b))
t.mouse((2, 1), B.LEFT, S.RELEASED)
b = sent(t)
test("lost: its release is reported", b.startswith(b"\x1b[<0;") and b.endswith(b"m"), repr(b))
t.mouse((3, 1))
b = sent(t)
test("lost: hover motion is reported again", b.startswith(b"\x1b[<35;"), repr(b))

t = scrolled(ANY)
t.mouse((1, 1), B.LEFT, S.PRESSED)                 # swallowed; release lost
t.write(b"\x1bc" + ANY)                             # program resets and turns reporting back on
test("reset: back at live", t.scroll_offset == 0, f"{t.scroll_offset}")
t.mouse((3, 1))
b = sent(t)
test("reset: hover motion is reported", b.startswith(b"\x1b[<35;"), repr(b))

t = scrolled(ANY)
t.mouse((1, 1), B.LEFT, S.PRESSED)                 # swallowed; release lost
t.write(b"\x1b[?1003l")                             # reporting off: the swallow is forgotten
t.mouse((3, 1))                                     # (nothing is reported with reporting off)
t.write(ANY)
t.scroll_offset = 0
t.mouse((3, 1))
b = sent(t)
test("reporting off clears swallow: later hover reported", b.startswith(b"\x1b[<35;"), repr(b))

t = scrolled()
t.key(K.A, S.PRESSED)
test("bare printable key() sends nothing, no snap", t.scroll_offset == 3, f"{t.scroll_offset}")
t.text("a")
test("text() after it snaps", t.scroll_offset == 0)

t = scrolled(); t.scroll_history(1)
test("scroll() never snaps", t.scroll_offset == 4)
t.scroll_offset = 2
test("scroll_offset setter never snaps", t.scroll_offset == 2)

print("PASS" if not errors else f"FAIL: {errors}")
sys.exit(1 if errors else 0)
