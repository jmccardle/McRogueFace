"""#595 TerminalLayer.mouse(pos) with button=None and state=None (plain motion) reports the
button the layer saw pressed and not yet released: a drag reaches a program in mode 1002, and
mode 1003 reports the held button instead of "no button". An explicit button still wins; the
release ends it; selection (#577) and swallowed presses (#573) are never held."""
import sys

import mcrfpy

B = mcrfpy.MouseButton
S = mcrfpy.InputState
errors = []


def test(name, got, want):
    if got == want:
        print(f"  PASS: {name}")
    else:
        errors.append(name)
        print(f"  FAIL: {name}: got {got!r}, want {want!r}")


class Term:
    def __init__(self, modes=b"", text=b"", scrollback=100):
        self.out = []
        self.t = mcrfpy.TerminalLayer(grid_size=(20, 6), scrollback=scrollback, on_output=self.out.append)
        self.t.on_select = lambda s: None
        if text:
            self.t.write(text)
        self.t.write(modes)
        self.out.clear()

    def m(self, *a, **k):
        k.setdefault("mods", "")
        self.t.mouse(*a, **k)
        b = b"".join(self.out)
        self.out.clear()
        return b


SGR = b"\x1b[?1006h"

# Mode 1002 (button events): a drag is reported with the held button, nothing without one.
t = Term(b"\x1b[?1002h" + SGR)
test("1002 press", t.m((2, 3), B.LEFT, S.PRESSED), b"\x1b[<0;3;4M")
test("1002 drag, button None", t.m((6, 3)), b"\x1b[<32;7;4M")
test("1002 release", t.m((6, 3), B.LEFT, S.RELEASED), b"\x1b[<0;7;4m")
test("1002 motion after release", t.m((8, 3)), b"")

# Mode 1003 (any event): the held button, then "no button" (35) once released.
t = Term(b"\x1b[?1003h" + SGR)
test("1003 motion, nothing held", t.m((1, 1)), b"\x1b[<35;2;2M")
t.m((1, 1), B.LEFT, S.PRESSED)
test("1003 motion, left held", t.m((4, 1)), b"\x1b[<32;5;2M")
test("1003 explicit button wins", t.m((5, 1), B.RIGHT), b"\x1b[<34;6;2M")
t.m((5, 1), B.LEFT, S.RELEASED)
test("1003 motion after release", t.m((6, 1)), b"\x1b[<35;7;2M")
t.m((6, 1), B.RIGHT, S.PRESSED)
test("1003 right held", t.m((7, 1)), b"\x1b[<34;8;2M")
t.m((7, 1), B.MIDDLE, S.PRESSED)
test("1003 right+middle held: the lowest (right)", t.m((8, 1)), b"\x1b[<34;9;2M")
t.m((8, 1), B.RIGHT, S.RELEASED)
test("1003 middle still held", t.m((9, 1)), b"\x1b[<33;10;2M")
t.m((9, 1), B.MIDDLE, S.RELEASED)
t.t.scroll((9, 1), (0, 1), mods=""); t.out.clear()
test("1003 a wheel step is not held", t.m((10, 1)), b"\x1b[<35;11;2M")

# Mode 1000: no motion reports at all, held or not.
t = Term(b"\x1b[?1000h" + SGR)
t.m((1, 1), B.LEFT, S.PRESSED)
test("1000 motion while held", t.m((3, 1)), b"")

# Selection (#577): a left drag with reporting off selects; motion with button None continues it.
t = Term(text=b"hello world")
sel = []
t.t.on_select = sel.append
t.m((0, 0), B.LEFT, S.PRESSED)
test("select: motion sends nothing", t.m((5, 0)), b"")
t.m((5, 0), B.LEFT, S.RELEASED)
test("select: selected", sel, ["hello"])

# Shift+drag while reporting: selecting, never reported, and the left button is not held.
t = Term(b"\x1b[?1003h" + SGR, text=b"hello world")
sel = []
t.t.on_select = sel.append
test("shift press sends nothing", t.m((0, 0), B.LEFT, S.PRESSED, mods="shift"), b"")
test("shift drag sends nothing", t.m((5, 0), mods="shift"), b"")
t.m((5, 0), B.LEFT, S.RELEASED, mods="shift")
test("shift drag selected", sel, ["hello"])
test("after selection: no button held", t.m((6, 0)), b"\x1b[<35;7;1M")

# Swallowed press (#573): scrolled back with reporting on, the press is swallowed and its motion
# too; it is never held, so motion after its release is "no button".
t = Term(b"\x1b[?1003h" + SGR, text=b"\r\n".join(b"line %d" % i for i in range(30)))
t.t.scroll_history(3)
test("swallowed press", t.m((1, 1), B.LEFT, S.PRESSED), b"")
test("motion of a swallowed press", t.m((2, 1)), b"")
test("its release", t.m((2, 1), B.LEFT, S.RELEASED), b"")
test("motion after the swallowed release", t.m((3, 1)), b"\x1b[<35;4;2M")

if errors:
    print(f"FAIL: {len(errors)} failed: {errors}")
    sys.exit(1)
print("PASS")
sys.exit(0)
