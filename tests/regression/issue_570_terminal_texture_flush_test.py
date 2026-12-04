"""#570: assigning TerminalLayer.texture flushes the mode-2048 size report it generates.

The report must be delivered by the assignment itself: not glued to the next write()/key()
output, not handed to an on_output assigned later, and an exception from on_output must
propagate out of the assignment.
"""
import sys
import mcrfpy

errors = []


def test(name, cond, msg=""):
    if cond:
        print(f"  PASS: {name}")
    else:
        errors.append(f"{name} {msg}")
        print(f"  FAIL: {name} {msg}")


FONT = mcrfpy.Font("assets/McRogueFaceMono-Regular.ttf")
TEX16 = mcrfpy.Texture.from_font(FONT, 16)
TEX24 = mcrfpy.Texture.from_font(FONT, 24)
assert (TEX16.sprite_width, TEX16.sprite_height) != (TEX24.sprite_width, TEX24.sprite_height)


def report(tex):
    return b"\x1b[48;5;20;%d;%dt" % (5 * tex.sprite_height, 20 * tex.sprite_width)


def make():
    out = []
    t = mcrfpy.TerminalLayer(texture=TEX16, grid_size=(20, 5), on_output=out.append)
    t.write(b"\x1b[?2048h")
    out.clear()
    return t, out


# A: the report comes out of the assignment itself
t, out = make()
t.texture = TEX24
test("A: report emitted by texture assignment", b"".join(out) == report(TEX24), repr(out))

# C: not prefixed to the next key() output
t, out = make()
t.texture = TEX24
out.clear()
t.key(mcrfpy.Key.ENTER, mcrfpy.InputState.PRESSED, ())
test("C: key() output is only the keystroke", b"".join(out) == b"\r", repr(out))

# D: never reaches an on_output assigned later
t, out = make()
t.texture = TEX24
later = []
t.on_output = later.append
t.write(b"x")
test("D: replacement on_output gets nothing", later == [], repr(later))


# E: an exception in on_output propagates out of the assignment
class Boom(Exception):
    pass


def boom(_):
    raise Boom("on_output failed")


t, out = make()
t.on_output = boom
try:
    t.texture = TEX24
except Boom:
    test("E: exception propagates from texture setter", True)
else:
    test("E: exception propagates from texture setter", False, "did not raise")

# F: a same-pixel-size assignment still resizes the emulator, which answers with one report;
# it is delivered by the assignment itself and nothing is left to prefix the next write()
t, out = make()
t.texture = mcrfpy.Texture.from_font(FONT, 16)
test("F: same-size assignment delivers one report", b"".join(out) == report(TEX16), repr(out))
n = len(out)
t.write(b"x")
test("F: later write() output is not prefixed", b"".join(out[n:]) == b"", repr(out))

if errors:
    print("FAIL:", errors)
    sys.exit(1)
print("PASS")
sys.exit(0)
