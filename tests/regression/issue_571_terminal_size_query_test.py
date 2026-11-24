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


FONTS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "src", "assets")
cands = [os.path.join(r, f) for r, _, fs in os.walk(FONTS) for f in fs if f == "JetBrains_Mono.ttf"]
FONT = mcrfpy.Font(cands[0]) if cands else mcrfpy.default_font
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


check(ask(b"\x1b[18t") == b"\x1b[8;5;20t", f"18t -> {ask(b'\x1b[18t')!r}")
check(ask(b"\x1b[14t") == b"\x1b[4;%d;%dt" % (5 * ch, 20 * cw), f"14t -> {ask(b'\x1b[14t')!r}")
check(ask(b"\x1b[16t") == b"\x1b[6;%d;%dt" % (ch, cw), f"16t -> {ask(b'\x1b[16t')!r}")

r = ask(b"\x1b[?2048h")
check(r == b"\x1b[48;5;20;%d;%dt" % (5 * ch, 20 * cw), f"?2048h immediate report -> {r!r}")

# (A resize with mode 2048 on is not reachable from Python: a Grid's size is fixed.)
out.clear()
t.texture = T24
r = b"".join(out)
check(r == b"\x1b[48;5;20;%d;%dt" % (5 * T24.sprite_height, 20 * T24.sprite_width),
      f"report after texture change -> {r!r}")
r = ask(b"\x1b[16t")
check(r == b"\x1b[6;%d;%dt" % (T24.sprite_height, T24.sprite_width), f"16t after texture change -> {r!r}")

# A layer given no texture uses the default atlas, so it answers too.
out2 = []
d = mcrfpy.TerminalLayer(texture=None, grid_size=(4, 2), on_output=out2.append)
d.write(b"\x1b[18t")
check(b"".join(out2) == b"\x1b[8;2;4t", f"default-atlas layer answers 18t -> {b''.join(out2)!r}")

if failures:
    print("FAIL:", len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
