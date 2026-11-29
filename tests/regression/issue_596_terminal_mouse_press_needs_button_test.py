"""#596 TerminalLayer.mouse(pos, None, PRESSED / RELEASED) raises ValueError: a press or release
needs a button (it used to send a press of button 3). A button with state=None is motion with
that button held (a drag), consistently with #595."""
import sys

import mcrfpy

B = mcrfpy.MouseButton
S = mcrfpy.InputState
errors = []


def test(name, cond, msg=""):
    if cond:
        print(f"  PASS: {name}")
    else:
        errors.append(name)
        print(f"  FAIL: {name} {msg}")


out = []
t = mcrfpy.TerminalLayer(grid_size=(20, 6), on_output=out.append)
t.write(b"\x1b[?1003h\x1b[?1006h")
out.clear()

for st in (S.PRESSED, S.RELEASED):
    for call in (lambda: t.mouse((2, 3), None, st, mods=""), lambda: t.mouse((2, 3), state=st, mods="")):
        try:
            call()
            test(f"button None, {st.name} raises", False, f"sent {out!r}")
        except ValueError as e:
            test(f"button None, {st.name} raises ValueError", "needs a button" in str(e), str(e))
        test(f"button None, {st.name}: nothing sent", out == [], repr(out))
        out.clear()

try:
    t.mouse((2, 3), None, S.REPEATED, mods="")
    test("REPEATED raises", False)
except ValueError:
    test("REPEATED raises ValueError", True)

t.mouse((2, 3), None, None, mods="")
test("button None, state None is motion", out == [b"\x1b[<35;3;4M"], repr(out))
out.clear()

# A button with state None is motion with that button held, in every motion mode.
t.mouse((2, 3), B.LEFT, mods="")
test("1003 LEFT, state None: drag", out == [b"\x1b[<32;3;4M"], repr(out))
out.clear()
t.write(b"\x1b[?1003l\x1b[?1002h")
out.clear()
t.mouse((4, 3), B.LEFT, mods="")
test("1002 LEFT, state None: drag", out == [b"\x1b[<32;5;4M"], repr(out))
out.clear()

doc = t.mouse.__doc__
test("docstring: press needs a button", "needs a button" in doc, doc)
test("docstring: REPEATED raises", "REPEATED" in doc, doc)

if errors:
    print(f"FAIL: {len(errors)} failed: {errors}")
    sys.exit(1)
print("PASS")
sys.exit(0)
