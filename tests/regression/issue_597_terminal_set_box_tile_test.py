"""#597 TerminalLayer set / fill / fill_rect / layer[x, y] = accept the box tile (0) and draw
it as print() draws a character the atlas lacks, so term.set(pos, term.texture.index(ch))
works for any ch. -1, the white tile (1) and an index past the atlas still raise ValueError."""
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


def fresh(texture=None):
    kw = {"texture": texture} if texture else {}
    return mcrfpy.TerminalLayer(grid_size=(10, 3), **kw)


t = fresh()
tex = t.texture
test("index of a missing char is the box tile", tex.index("♥") == tex.box_tile == 0)

# Reference: what print() draws for a missing character.
t.print("♥", pos=(0, 0))
test("print draws the box tile", t.at((0, 0)) == 0, t.at((0, 0)))

for label, call, cells in [
    ("set", lambda L: L.set((2, 1), tex.index("♥")), [(2, 1)]),
    ("set(0)", lambda L: L.set((3, 1), 0), [(3, 1)]),
    ("fill", lambda L: L.fill(0), [(x, y) for x in range(10) for y in range(3)]),
    ("fill_rect", lambda L: L.fill_rect((1, 1), (3, 2), 0), [(x, y) for x in (1, 2, 3) for y in (1, 2)]),
    ("setitem", lambda L: L.__setitem__((4, 2), 0), [(4, 2)]),
]:
    L = fresh()
    try:
        call(L)
    except Exception as e:
        test(f"{label} accepts the box tile", False, f"{type(e).__name__}: {e}")
        continue
    shown = [L.at(c) for c in cells]
    test(f"{label} draws the box tile", all(v == 0 for v in shown), repr(shown))
    test(f"{label} leaves the cursor", L.cursor == (0, 0), repr(L.cursor))

# A neighbour is untouched and the box does not shift anything after it.
L = fresh()
L.print("abc", pos=(0, 0))
L.set((1, 0), 0)
test("box between glyphs", [L.at((x, 0)) for x in range(3)] == [tex.index("a"), 0, tex.index("c")])

# An atlas that has U+FFFD: the box still draws (another codepoint the atlas lacks is used).
FONTS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "fonts")
font = mcrfpy.Font(os.path.join(FONTS, "DejaVuSansMono-Bold.ttf"))
tex2 = mcrfpy.Texture.from_font(font, 16, codepoints=[(0x20, 0x7E), "\ufffd"])
test("DejaVu has U+FFFD", tex2.index("\ufffd") > 1, repr(tex2.missing))
L = fresh(tex2)
L.set((0, 0), 0)
L.print("\ufffd", pos=(1, 0))
test("atlas with U+FFFD: set(0) draws the box", L.at((0, 0)) == 0, L.at((0, 0)))
test("atlas with U+FFFD: U+FFFD draws its glyph", L.at((1, 0)) == tex2.index("\ufffd"), L.at((1, 0)))

# Still rejected: -1, the white tile, past the atlas.
for idx, what in ((-1, "-1"), (tex.white_tile, "the white tile"), (10 ** 6, "past the atlas")):
    for label, call in [
        ("set", lambda L, i=idx: L.set((0, 0), i)),
        ("fill", lambda L, i=idx: L.fill(i)),
        ("fill_rect", lambda L, i=idx: L.fill_rect((0, 0), (2, 2), i)),
        ("setitem", lambda L, i=idx: L.__setitem__((0, 0), i)),
    ]:
        L = fresh()
        L.print("x", pos=(0, 0))
        try:
            call(L)
            test(f"{label}({what}) raises", False)
        except ValueError:
            test(f"{label}({what}) raises ValueError", L.at((0, 0)) == tex.index("x"))

if errors:
    print(f"FAIL: {len(errors)} failed: {errors}")
    sys.exit(1)
print("PASS")
sys.exit(0)
