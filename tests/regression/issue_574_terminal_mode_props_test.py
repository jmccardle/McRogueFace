"""#574: TerminalLayer.alt_screen / mouse_tracking / alternate_scroll, and the wheel recipe."""
import sys
import mcrfpy

fails = []


def check(name, cond):
    if not cond:
        fails.append(name)
        print("FAIL:", name)


def make():
    t = mcrfpy.TerminalLayer(grid_size=(20, 5), scrollback=100)
    out = []
    t.on_output = out.append
    return t, out


t, out = make()
check("alt_screen default False", t.alt_screen is False)
check("mouse_tracking default False", t.mouse_tracking is False)
check("alternate_scroll default True (ghostty default)", t.alternate_scroll is True)
for p in ("alt_screen", "mouse_tracking", "alternate_scroll"):
    check(p + " is bool", isinstance(getattr(t, p), bool))
    try:
        setattr(t, p, True)
        check(p + " read-only", False)
    except AttributeError:
        pass

check("alt_screen on", (t.write(b"\x1b[?1049h"), t.alt_screen)[1] is True)
t.write(b"\x1b[?1049l")
check("alt_screen off", t.alt_screen is False)

for mode in (1000, 1002, 1003):
    t.write(b"\x1b[?%dh" % mode)
    check("mouse_tracking on %d" % mode, t.mouse_tracking is True)
    t.write(b"\x1b[?%dl" % mode)
    check("mouse_tracking off %d" % mode, t.mouse_tracking is False)
t.write(b"\x1b[?1006h")
check("SGR format alone is not tracking", t.mouse_tracking is False)

t.write(b"\x1b[?1007l")
check("alternate_scroll off first", t.alternate_scroll is False)
t.write(b"\x1b[?1007h")
check("alternate_scroll on", t.alternate_scroll is True)
t.write(b"\x1b[?1007l")
check("alternate_scroll off", t.alternate_scroll is False)

# scroll_history() on the alt screen: no raise, offset stays 0
t, out = make()
t.write(b"".join(b"line %d\r\n" % i for i in range(30)))
t.write(b"\x1b[?1049h")
try:
    t.scroll_history(5)
    t.scroll_history(-5)
except Exception as e:
    check("scroll on alt screen does not raise: %r" % e, False)
check("scroll offset stays 0 on alt screen", t.scroll_offset == 0)


# the documented wheel recipe
def wheel(term, pos, up):
    delta = mcrfpy.Vector(0, 1 if up else -1)
    if term.mouse_tracking:
        term.scroll(pos, delta)
    elif term.alt_screen and term.alternate_scroll:
        term.key(mcrfpy.Key.UP if up else mcrfpy.Key.DOWN)
    else:
        term.scroll_history(3 if up else -3)


t, out = make()
t.write(b"".join(b"line %d\r\n" % i for i in range(30)))
wheel(t, (0, 0), True)
check("recipe: viewport scrolls", t.scroll_offset == 3 and out == [])
t.write(b"\x1b[?1049h\x1b[?1007h")
wheel(t, (0, 0), True)
check("recipe: alternate scroll sends an arrow", out == [b"\x1b[A"])
out.clear()
t.write(b"\x1b[?1000h\x1b[?1006h")
wheel(t, (0, 0), True)
check("recipe: tracking forwards the wheel", out == [b"\x1b[<64;1;1M"])

if fails:
    sys.exit(1)
print("PASS")
sys.exit(0)
