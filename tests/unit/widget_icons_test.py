"""#730 (plan-730 §7): the engine's icons are glyphs of its shipped font.

Reads the list from src/widgets/Icons.h (its MCRF_ICON lines) and checks each code point is in
the font (Texture.from_font reports none missing) and in the widget atlas (a TextArea, which
draws with it, draws the icon: neither blank nor the fallback for a missing glyph). Also each is a valid Button icon.
"""
import atexit
import os
import re
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "regression"))
import _png  # noqa: E402
import mcrfpy  # noqa: E402
from mcrfpy import automation  # noqa: E402

errors = []
TMP = tempfile.mkdtemp(prefix="mcrf730_icons_")
atexit.register(shutil.rmtree, TMP, True)


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


header = os.path.join(HERE, "..", "..", "src", "widgets", "Icons.h")
with open(header, encoding="utf-8") as f:
    icons = [(m.group(1), int(m.group(2), 16))
             for m in re.finditer(r"MCRF_ICON\((\w+),\s*0x([0-9A-Fa-f]+)\)", f.read())]
check(len(icons) >= 20, f"{len(icons)} icons listed in Icons.h")
names = [n for n, _ in icons]
check(len(set(names)) == len(names), "no name twice")
for required in ("close", "minimize", "restore", "copy", "paste", "run", "submit", "clear",
                 "edit", "explorer", "refresh", "resize_grip"):
    check(required in names, f"the {required} icon is listed")

# ---- in the font -----------------------------------------------------------------------------
tex = mcrfpy.Texture.from_font(mcrfpy.default_font, 16, codepoints=[cp for _, cp in icons])
check(list(tex.missing) == [], f"every icon is in the engine font: missing {[hex(c) for c in tex.missing]}")

# ---- in the widget atlas: drawn by a TextArea ------------------------------------------------
theme = mcrfpy.theme
saved = theme.copy()
theme.input_bg = (0, 0, 0, 255)
theme.input_bg_focused = (0, 0, 0, 255)
theme.text = (255, 255, 255)
PAD = int(theme.padding)
sc = mcrfpy.Scene("t730_icons")
mcrfpy.current_scene = sc
ta = mcrfpy.TextArea(log=True, pos=(0, 0), size=(1000, 200))
sc.children.append(ta)
CW, CH = int(ta.cell_size.x), int(ta.cell_size.y)
# Each icon in its own cell, a blank cell between; first a code point no atlas has (a private-use
# plane character), to see what a glyph the atlas lacks looks like (the renderer's fallback).
FALLBACK = 0x10FFFD
ta.write(chr(FALLBACK) + " " + "".join(chr(cp) + " " for _, cp in icons))
path = os.path.join(TMP, "icons.png")
automation.screenshot(path)
w, h, ch, data = _png.read_png(path)
cols = (1000 - 2 * PAD) // CW


def cell_bits(cell):
    cx, cy = cell % cols, cell // cols
    x0, y0 = PAD + cx * CW, PAD + cy * CH
    bits = []
    for y in range(y0, y0 + CH):
        for x in range(x0, x0 + CW):
            i = (y * w + x) * ch
            bits.append(data[i] + data[i + 1] + data[i + 2] > 200)
    return bits


fallback = cell_bits(0)
not_drawn = []
for k, (name, cp) in enumerate(icons):
    bits = cell_bits(2 * (k + 1))
    if not any(bits) or bits == fallback:
        not_drawn.append(name)
check(not_drawn == [], f"the widget atlas draws every icon (not blank, not the fallback): {not_drawn}")

# ---- each is a Button icon -------------------------------------------------------------------
for name, cp in icons:
    b = mcrfpy.Button(icon=chr(cp))
    if b.icon != chr(cp) or b.w <= 0:
        check(False, f"Button(icon={name})")
check(True, "every icon makes a Button")

theme.update(saved)
if errors:
    print(f"FAIL: {len(errors)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
