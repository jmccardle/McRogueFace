"""Regression gate for #571 - TerminalLayer answers size queries.

libghostty-vt ignores CSI 14t/16t/18t and mode 2048 unless GHOSTTY_TERMINAL_OPT_SIZE is
registered. The layer reports its grid size in cells and the texture's sprite size as the cell
size in pixels. (A layer always has a texture: None assigns the shared default atlas.)
"""
import os
import sys

import mcrfpy

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


FONT_PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "assets", "McRogueFaceMono-Regular.ttf")
if not os.path.isfile(FONT_PATH):
    print("FAIL: missing", FONT_PATH)
    sys.exit(1)
FONT = mcrfpy.Font(FONT_PATH)
T16 = mcrfpy.Texture.from_font(FONT, 16)
T24 = mcrfpy.Texture.from_font(FONT, 24)

out = []
g = mcrfpy.Grid(grid_size=(20, 5), texture=T16, layers=[])
t = mcrfpy.TerminalLayer(texture=T16, on_output=out.append)
g.add_layer(t)
cw, ch = T16.sprite_width, T16.sprite_height


def ask(seq):
    out.clear()
    t.write(seq)
    return b"".join(out)


r = ask(b"\x1b[18t")
check(r == b"\x1b[8;5;20t", f"18t -> {r!r}")
r = ask(b"\x1b[14t")
check(r == b"\x1b[4;%d;%dt" % (5 * ch, 20 * cw), f"14t -> {r!r}")
r = ask(b"\x1b[16t")
check(r == b"\x1b[6;%d;%dt" % (ch, cw), f"16t -> {r!r}")
r = ask(b"\x1b[?2048h")
check(r == b"\x1b[48;5;20;%d;%dt" % (5 * ch, 20 * cw), f"?2048h immediate report -> {r!r}")

# The ?2048h report after a texture change is delivered by #570's setter-level flush and is
# tested there. Here only the new cell size is checked: it ends the reply to a fresh 16t
# (a not-yet-flushed report may precede it on a branch without #570).
t.texture = T24
r = ask(b"\x1b[16t")
check(r.endswith(b"\x1b[6;%d;%dt" % (T24.sprite_height, T24.sprite_width)), f"16t after texture change -> {r!r}")

# A layer given no texture uses the default atlas, so it answers too.
out2 = []
d = mcrfpy.TerminalLayer(texture=None, grid_size=(4, 2), on_output=out2.append)
d.write(b"\x1b[18t")
r = b"".join(out2)
check(r == b"\x1b[8;2;4t", f"default-atlas layer answers 18t -> {r!r}")

if failures:
    print("FAIL:", len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
