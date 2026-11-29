"""#597 TerminalLayer set / fill / fill_rect / layer[x, y] = (and GridPoint writes) take a
one-character str as well as a tile index. A str writes exactly that character, as
print(ch, pos=...) does: screen_text() and selected_text() return it, it draws the box tile while
the atlas lacks it, and its glyph once an atlas that has it is swapped in. The box tile (0) stands
for no character and raises ValueError naming the fix; so do -1, the white tile and past the atlas.
A str that is not one character, a control or a zero-width character raises as print() would; a
wide character fills two cells and raises at the last column."""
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


def raises(name, exc, fn, needle=None):
    try:
        fn()
    except exc as e:
        test(name, needle is None or needle in str(e), f"message {e!r} lacks {needle!r}")
    except Exception as e:
        test(name, False, f"raised {type(e).__name__}: {e}")
    else:
        test(name, False, "did not raise")


FONTS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "fonts")
HEART = "♥"


def fresh(texture=None, cols=10, rows=3):
    kw = {"texture": texture} if texture else {}
    return mcrfpy.TerminalLayer(grid_size=(cols, rows), **kw)


t = fresh()
tex = t.texture
test("the bundled atlas lacks the heart", tex.index(HEART) == tex.box_tile == 0)

# --- a str writes that character, on every writer ----------------------------------------
print("=== str writes the character ===")
for label, call, cells in [
    ("set", lambda L: L.set((2, 1), HEART), [(2, 1)]),
    ("fill", lambda L: L.fill(HEART), [(x, y) for x in range(10) for y in range(3)]),
    ("fill_rect", lambda L: L.fill_rect((1, 1), (3, 2), HEART), [(x, y) for x in (1, 2, 3) for y in (1, 2)]),
    ("fill_rect(index=)", lambda L: L.fill_rect((1, 1), (3, 2), index=HEART), [(x, y) for x in (1, 2, 3) for y in (1, 2)]),
    ("setitem", lambda L: L.__setitem__((4, 2), HEART), [(4, 2)]),
    ("TileLayer.set", lambda L: mcrfpy.TileLayer.set(L, (2, 1), HEART), [(2, 1)]),
]:
    L = fresh()
    try:
        call(L)
    except Exception as e:
        test(f"{label} accepts a str", False, f"{type(e).__name__}: {e}")
        continue
    rows = L.screen_text().split("\n")
    test(f"{label}: screen_text() holds the character",
         all(rows[y][x] == HEART for x, y in cells), repr(L.screen_text()))
    test(f"{label}: no other character in the text", L.screen_text().count(HEART) == len(cells))
    test(f"{label}: a missing character draws the box tile", all(L.at(c) == 0 for c in cells))
    test(f"{label} leaves the cursor", L.cursor == (0, 0), repr(L.cursor))

# GridPoint write of a TerminalLayer cell.
grid = mcrfpy.Grid(grid_size=(10, 3), texture=mcrfpy.default_texture)
gl = mcrfpy.TerminalLayer(name="term", grid_size=(10, 3))
grid.add_layer(gl)
grid.at(3, 1).term = HEART
test("GridPoint write takes a str", gl.screen_text().split("\n")[1][3] == HEART, repr(gl.screen_text()))

# set() is print(ch, pos=) for one character.
a, b = fresh(), fresh()
a.set((5, 1), "q")
b.print("q", pos=(5, 1))
test("set(pos, ch) == print(ch, pos=pos)", a.screen_text() == b.screen_text() and a.at((5, 1)) == b.at((5, 1)))

# selected_text() returns the character, not a placeholder.
L = fresh()
L.on_output = lambda b: None
L.print("ab", pos=(0, 0))
L.set((2, 0), HEART)
L.mouse((0.1, 0), mcrfpy.MouseButton.LEFT, mcrfpy.InputState.PRESSED, mods="")
L.mouse((2.9, 0), mods="")
L.mouse((2.9, 0), mcrfpy.MouseButton.LEFT, mcrfpy.InputState.RELEASED, mods="")
test("selected_text() returns the character", L.selected_text() == "ab" + HEART, repr(L.selected_text()))

# An atlas that has the character shows it once swapped in.
font = mcrfpy.Font(os.path.join(FONTS, "DejaVuSansMono.ttf"))
tex2 = mcrfpy.Texture.from_font(font, 16, codepoints=[(0x20, 0x7E), HEART])
test("DejaVu has the heart", tex2.index(HEART) > 1, repr(tex2.missing))
L = fresh()
L.set((0, 0), HEART)
test("before the swap: box", L.at((0, 0)) == 0)
L.texture = tex2
test("after the swap: the heart's glyph", L.at((0, 0)) == tex2.index(HEART), L.at((0, 0)))
test("after the swap: same text", L.screen_text().startswith(HEART))
L = fresh(tex2)
L.set((1, 0), HEART)
test("set(pos, ch) on an atlas that has it draws it", L.at((1, 0)) == tex2.index(HEART))

# --- a wide character ------------------------------------------------------------------
print("=== wide ===")
wide_font = mcrfpy.Font(os.path.join(FONTS, "DroidSansFallback-subset.ttf"))
TW = mcrfpy.Texture.from_font(wide_font, 16, codepoints=[(0x20, 0x7E), (0x65E5, 0x65E5)])
L = fresh(TW, cols=5, rows=1)
L.set((1, 0), "日")
test("wide char fills two cells", L.at((1, 0)) == TW.index(0x65E5) and L.at((2, 0)) == TW.index(0x65E5) + 1,
     repr([L.at((x, 0)) for x in range(5)]))
test("wide char in the text", L.screen_text().strip() == "日", repr(L.screen_text()))
raises("wide char at the last column", ValueError, lambda: L.set((4, 0), "日"), "last column")
L = fresh(cols=5, rows=1)   # an atlas without it: still two cells wide, as print() places it
L.set((0, 0), "日")
L.set((2, 0), "x")
test("missing wide char keeps its width", L.screen_text().rstrip() == "日x", repr(L.screen_text()))
raises("missing wide char at the last column", ValueError, lambda: L.set((4, 0), "日"), "last column")

# --- what raises -----------------------------------------------------------------------
print("=== raises ===")
writers = [
    ("set", lambda L, v: L.set((0, 0), v)),
    ("fill", lambda L, v: L.fill(v)),
    ("fill_rect", lambda L, v: L.fill_rect((0, 0), (2, 2), v)),
    ("setitem", lambda L, v: L.__setitem__((0, 0), v)),
]
cases = [
    (0, ValueError, "pass the character itself, e.g. set(pos, ch)", "the box tile"),
    (-1, ValueError, "no codepoint", "-1"),
    (tex.white_tile, ValueError, "white tile", "the white tile"),
    (10 ** 6, ValueError, "no codepoint", "past the atlas"),
    ("ab", ValueError, "use print(", "a length-2 str"),
    ("", ValueError, "length 0", "an empty str"),
    ("\x1b", ValueError, "control character", "ESC"),
    ("\n", ValueError, "control character", "a newline"),
    ("\t", ValueError, "control character", "a tab"),
    ("́", ValueError, "zero width", "a combining mark"),
    ("\ud800", ValueError, "control character", "a surrogate"),
    (1.5, TypeError, "tile index (int) or a one-character str", "a float"),
    (True, TypeError, "tile index (int) or a one-character str", "a bool"),
]
for value, exc, needle, what in cases:
    for label, call in writers:
        L = fresh()
        L.print("x", pos=(0, 0))
        raises(f"{label}({what}) raises {exc.__name__}", exc, lambda: call(L, value), needle)
        test(f"{label}({what}) printed nothing", L.screen_text().split("\n")[0] == "x" and L.at((0, 0)) == tex.index("x"))
raises("GridPoint write of tile 0", ValueError, lambda: setattr(grid.at(0, 0), "term", 0), "box tile")

if errors:
    print(f"FAIL: {len(errors)} failed: {errors}")
    sys.exit(1)
print("PASS")
sys.exit(0)
