"""#576: TerminalLayer.resize(cols, rows) resizes a DETACHED layer.

A layer is sized when it is attached to a grid and an attached layer always matches its grid,
so resize() is refused (RuntimeError) while attached: detach, resize, then attach to a grid of
the new size. The emulator reflows its content (ghostty_terminal_resize): the screen and the
scrollback survive, and a program that enabled the in-band size report (mode 2048) gets one,
delivered by the call itself (an exception from on_output propagates, as for #570).
"""
import os
import sys

import mcrfpy

errors = []


def test(name, cond, msg=""):
    if cond:
        print(f"  PASS: {name}")
    else:
        errors.append(f"{name} {msg}")
        print(f"  FAIL: {name} {msg}")


def raises(name, exc, fn, needle=None):
    try:
        fn()
    except exc as e:
        test(name, needle is None or needle in str(e), f"message {str(e)!r} lacks {needle!r}")
        return
    except Exception as e:
        test(name, False, f"raised {type(e).__name__}: {e}")
        return
    test(name, False, f"did not raise {exc.__name__}")


FONT_PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "assets", "McRogueFaceMono-Regular.ttf")
FONT = mcrfpy.Font(FONT_PATH)
T16 = mcrfpy.Texture.from_font(FONT, 16)
CW, CH = T16.sprite_width, T16.sprite_height


def report(cols, rows):
    return b"\x1b[48;%d;%d;%d;%dt" % (rows, cols, rows * CH, cols * CW)


def numbered(t, n):
    """n lines 'line 00'..; the last one is left without a newline."""
    t.write("\r\n".join(f"line {i:02d}" for i in range(n)))


# --- 1. content and scrollback survive; resize goes through the emulator ----------------
print("content + scrollback")
out = []
t = mcrfpy.TerminalLayer(texture=T16, grid_size=(20, 5), on_output=out.append)
numbered(t, 12)                      # 12 lines on a 5-row screen: 7 in scrollback
test("setup: 7 rows in scrollback", t.scrollback_rows == 7, f"got {t.scrollback_rows}")
test("setup: live screen shows the last 5", t.screen_text() == "\n".join(f"line {i:02d}" for i in range(7, 12)),
     repr(t.screen_text()))

t.resize(30, 5)                      # cols +10
test("cols+10: grid_size", tuple(t.grid_size) == (30, 5), f"got {tuple(t.grid_size)}")
test("cols+10: screen unchanged", t.screen_text() == "\n".join(f"line {i:02d}" for i in range(7, 12)),
     repr(t.screen_text()))
test("cols+10: scrollback kept", t.scrollback_rows == 7, f"got {t.scrollback_rows}")
test("cols+10: cells follow the new size", t.at(29, 4) is not None)

t.resize(30, 6)                      # rows +1: one row comes back out of the scrollback
test("rows+1: grid_size", tuple(t.grid_size) == (30, 6), f"got {tuple(t.grid_size)}")
test("rows+1: a scrollback row is pulled onto the screen",
     t.screen_text() == "\n".join(f"line {i:02d}" for i in range(6, 12)), repr(t.screen_text()))
test("rows+1: scrollback one shorter", t.scrollback_rows == 6, f"got {t.scrollback_rows}")

t.resize(30, 5)                      # rows -1: the top row goes back into the scrollback
test("rows-1: screen", t.screen_text() == "\n".join(f"line {i:02d}" for i in range(7, 12)), repr(t.screen_text()))
test("rows-1: scrollback", t.scrollback_rows == 7, f"got {t.scrollback_rows}")

t.resize(20, 5)                      # cols -10, back to the start
test("cols-10: screen", t.screen_text() == "\n".join(f"line {i:02d}" for i in range(7, 12)), repr(t.screen_text()))
test("cols-10: scrollback", t.scrollback_rows == 7, f"got {t.scrollback_rows}")

# Narrower than a line: the line is soft-wrapped onto two rows (reflow), not cut.
t.resize(4, 5)
test("cols 4: 'line 11' wraps onto two rows", t.screen_text().split("\n")[-2:] == ["line", " 11"],
     repr(t.screen_text()))
t.resize(20, 5)
test("cols 20 again: the wrapped line is joined back",
     t.screen_text() == "\n".join(f"line {i:02d}" for i in range(7, 12)), repr(t.screen_text()))
test("no output without mode 2048", out == [], repr(out))

# --- 2. scrolled back: the viewport keeps its top line --------------------------------------
# libghostty keeps the line at the top of a scrolled-back viewport where it is; scroll_offset
# (rows back from the live screen's top) changes by however much the live screen moved.
print("scrolled back")
t = mcrfpy.TerminalLayer(texture=T16, grid_size=(20, 5), on_output=out.append)
numbered(t, 12)
t.scroll_offset = 3
test("setup: viewport shows lines 04-08", t.screen_text() == "\n".join(f"line {i:02d}" for i in range(4, 9)),
     repr(t.screen_text()))
# (size, scroll_offset after, scrollback_rows after); the viewport's top stays at 'line 04'
for size, offset, sb in [((20, 6), 2, 6),    # rows+1: the live screen gains a row from the scrollback
                         ((20, 4), 4, 8),    # rows-2: two rows go back into the scrollback
                         ((30, 4), 4, 8),    # cols+10: nothing wraps, nothing moves
                         ((10, 5), 3, 7)]:   # cols-20 (no line is wider than 7), rows+1
    t.resize(*size)
    test(f"resize to {size}: scroll_offset {offset}", t.scroll_offset == offset, f"got {t.scroll_offset}")
    test(f"resize to {size}: scrollback_rows {sb}", t.scrollback_rows == sb, f"got {t.scrollback_rows}")
    test(f"resize to {size}: viewport still starts at 'line 04'",
         t.screen_text().split("\n")[0] == "line 04" and len(t.screen_text().split("\n")) == size[1],
         repr(t.screen_text()))
t.scroll_offset = 0
test("back to live: the last line is there", t.screen_text().split("\n")[-1] == "line 11", repr(t.screen_text()))
t.resize(20, 5)
test("scrollback survives the round trip", t.scrollback_rows == 7, f"got {t.scrollback_rows}")
t.scroll_offset = 7
test("the whole scrollback can still be scrolled to", t.screen_text().split("\n")[0] == "line 00",
     repr(t.screen_text()))

# --- 3. the in-band size report (mode 2048) ------------------------------------------------
print("mode 2048")
out = []
t = mcrfpy.TerminalLayer(texture=T16, grid_size=(20, 5), on_output=out.append)
t.write(b"\x1b[?2048h")
test("setup: ?2048h reports at once", b"".join(out) == report(20, 5), repr(out))
out.clear()
t.resize(30, 6)
test("resize reports the new size, delivered by the call", b"".join(out) == report(30, 6), repr(out))
out.clear()
t.write(b"\x1b[18t")
test("18t after resize", b"".join(out) == b"\x1b[8;6;30t", repr(out))
out.clear()
t.write(b"\x1b[?2048l")
t.resize(20, 5)
test("no report once the program turned 2048 off", out == [], repr(out))


def boom(data):
    raise ZeroDivisionError("on_output failed")


t = mcrfpy.TerminalLayer(texture=T16, grid_size=(20, 5), on_output=out.append)
t.write(b"\x1b[?2048h")
t.on_output = boom
raises("an exception from on_output propagates out of resize()", ZeroDivisionError, lambda: t.resize(25, 5),
       "on_output failed")
test("the resize itself happened", tuple(t.grid_size) == (25, 5), f"got {tuple(t.grid_size)}")

# --- 4. attached layers refuse; detach -> resize -> attach ----------------------------------
print("attached")
t = mcrfpy.TerminalLayer(texture=T16, on_output=out.append)
g = mcrfpy.Grid(grid_size=(20, 5), texture=T16, layers=[])
g.add_layer(t)
numbered(t, 3)
raises("resize() on an attached layer", RuntimeError, lambda: t.resize(30, 6), "detach")
test("refused resize left the size alone", tuple(t.grid_size) == (20, 5), f"got {tuple(t.grid_size)}")
g.remove_layer(t)
t.resize(30, 6)
raises("attaching to a grid of the old size is refused", ValueError, lambda: g.add_layer(t))
g2 = mcrfpy.Grid(grid_size=(30, 6), texture=T16, layers=[])
g2.add_layer(t)
test("attached to a grid of the new size", tuple(t.grid_size) == (30, 6) and t.grid is not None)
test("content kept across detach/resize/attach", t.screen_text().startswith("line 00\nline 01\nline 02"),
     repr(t.screen_text()))
raises("still refused once attached again", RuntimeError, lambda: t.resize(20, 5))
t.grid = None
t.resize(20, 5)
test("the layer.grid = None detach also allows resize", tuple(t.grid_size) == (20, 5))

# --- 5. a layer with no size yet: resize gives it one ---------------------------------------
print("unsized")
u = mcrfpy.TerminalLayer(texture=T16, on_output=out.append)
raises("write() on an unsized layer", RuntimeError, lambda: u.write("x"))
u.resize(8, 2)
u.write("hi")
test("resize gives an unsized layer its emulator", u.screen_text() == "hi\n" and tuple(u.grid_size) == (8, 2),
     repr(u.screen_text()))

# --- 6. argument validation ------------------------------------------------------------------
print("arguments")
v = mcrfpy.TerminalLayer(texture=T16, grid_size=(4, 2))
raises("cols 0", ValueError, lambda: v.resize(0, 2), "positive")
raises("rows 0", ValueError, lambda: v.resize(4, 0), "positive")
raises("negative", ValueError, lambda: v.resize(-1, 2), "positive")
raises("too big", ValueError, lambda: v.resize(9000, 2), "8192")
raises("float", TypeError, lambda: v.resize(4.0, 2))
raises("one arg", TypeError, lambda: v.resize(4))
test("refused calls left the size alone", tuple(v.grid_size) == (4, 2), f"got {tuple(v.grid_size)}")
v.resize(cols=5, rows=3)
test("keyword arguments", tuple(v.grid_size) == (5, 3), f"got {tuple(v.grid_size)}")

if errors:
    print(f"FAIL: {len(errors)}")
    for e in errors:
        print("  -", e)
    sys.exit(1)
print("PASS")
sys.exit(0)
