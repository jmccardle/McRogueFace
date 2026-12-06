"""#565: the smaller protocol items left out of the first TerminalLayer.

- SGR 58 underline colour: underlines draw in it (else in the text colour).
- Curly, dotted and dashed underlines (SGR 4:3 / 4:4 / 4:5) draw distinctly from a single line.
- Kitty keyboard "report all keys": text keys send their release too.
- XTWINOPS CSI 14 t / 18 t get a reply through on_output (#571 wired the size callback).
"""
import atexit
import os
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _png  # noqa: E402
import mcrfpy  # noqa: E402
from mcrfpy import automation  # noqa: E402

errors = []
TMP = tempfile.mkdtemp(prefix="mcrf565_")
atexit.register(shutil.rmtree, TMP, True)
K, S = mcrfpy.Key, mcrfpy.InputState


def check(name, ok, detail=""):
    if ok:
        print(f"  PASS: {name}")
    else:
        errors.append(name)
        print(f"  FAIL: {name} {detail}")


TEX = mcrfpy.Texture.from_font(mcrfpy.Font("assets/McRogueFaceMono-Regular.ttf"), 16, codepoints=[(0x20, 0x7E)])
CW, CH = TEX.sprite_width, TEX.sprite_height
UL, ULT = TEX.underline_position, TEX.underline_thickness

# --- drawing ---------------------------------------------------------------------------------
t = mcrfpy.TerminalLayer(texture=TEX, grid_size=(8, 1), z_index=-1)
sc = mcrfpy.Scene("t565")
g = mcrfpy.Grid(grid_size=(8, 1), pos=(0, 0), size=(8 * CW, CH), texture=TEX, layers=[t])
g.center = (8 * CW / 2, CH / 2)
sc.children.append(g)
mcrfpy.current_scene = sc
t.show_cursor = False
t.background = mcrfpy.Color(0, 0, 80)
on = "\x1b[0;38;2;255;0;0m"
t.write((f"{on}\x1b[4m "                       # 0: single, text colour
         f"{on}\x1b[4;58;2;0;255;0m "          # 1: single, SGR 58 truecolor
         f"{on}\x1b[4;58;5;21m "               # 2: single, SGR 58 palette
         f"{on}\x1b[4:3;58;2;0;255;0m "        # 3: curly
         f"{on}\x1b[4:4;58;2;0;255;0m "        # 4: dotted
         f"{on}\x1b[4:5;58;2;0;255;0m "        # 5: dashed
         f"{on}\x1b[4:2;58;2;0;255;0m "        # 6: double, SGR 58
         "\x1b[0m").encode())
path = os.path.join(TMP, "s.png")
mcrfpy.step(0)
automation.screenshot(path)
W, H, NCH, DATA = _png.read_png(path, crop_w=8 * CW, crop_h=CH)


def px(cx, x, y):
    i = (y * W + cx * CW + x) * NCH
    return tuple(DATA[i:i + 3])


def lit(cx, colour):
    return {(x, y) for y in range(CH) for x in range(CW) if px(cx, x, y) == colour}


RED, GREEN = (255, 0, 0), (0, 255, 0)
pal = t.palette
BLUE21 = (pal[21].r, pal[21].g, pal[21].b)
single = {(x, y) for x in range(CW) for y in range(UL, UL + ULT)}
check("no SGR 58: the underline is the text colour", lit(0, RED) == single, f"{sorted(lit(0, RED))[:6]}")
check("SGR 58;2: the underline is that colour", lit(1, GREEN) == single and not lit(1, RED))
check("SGR 58;5: a palette underline colour", lit(2, BLUE21) == single, f"{px(2, CW // 2, UL)} vs {BLUE21}")
check("SGR 58 colours a double underline", len(lit(6, GREEN)) == 2 * len(single) and not lit(6, RED))

curly, dotted, dashed = lit(3, GREEN), lit(4, GREEN), lit(5, GREEN)
check("curly is drawn", bool(curly))
check("curly leaves the single line's rows (a wave)", any(y not in range(UL, UL + ULT) for _, y in curly), f"{sorted(curly)}")
check("curly covers every column once per stripe row", {x for x, _ in curly} == set(range(CW)) and len(curly) == CW * ULT,
      f"{sorted(curly)}")
check("dotted is drawn on the underline rows only", bool(dotted) and all(UL <= y < UL + ULT for _, y in dotted))
check("dotted has gaps", {x for x, _ in dotted} != set(range(CW)), f"{sorted(dotted)}")
check("dashed is drawn on the underline rows only", bool(dashed) and all(UL <= y < UL + ULT for _, y in dashed))
check("dashed has gaps", {x for x, _ in dashed} != set(range(CW)), f"{sorted(dashed)}")
check("dotted, dashed and curly differ from each other and from single",
      len({frozenset(s) for s in (single, curly, dotted, dashed)}) == 4)

# --- kitty report all keys: text keys release too ---------------------------------------------
out = []
k = mcrfpy.TerminalLayer(texture=TEX, grid_size=(10, 2), on_output=out.append)


def sent(fn):
    out.clear()
    fn()
    return b"".join(out)


k.write(b"\x1b[>10u")   # report events | report all keys
r = sent(lambda: k.key(K.A, S.PRESSED, ()))
check("report all: a letter's press is an escape code", r == b"\x1b[97u", repr(r))
r = sent(lambda: k.key(K.A, S.RELEASED, ()))
check("report all: ...and its release is sent", r == b"\x1b[97;1:3u", repr(r))
r = sent(lambda: k.key(K.SPACE, S.RELEASED, ()))
check("report all: Space's release is sent", r == b"\x1b[32;1:3u", repr(r))
k.write(b"\x1b[<u")
r = sent(lambda: k.key(K.A, S.RELEASED, ()))
check("legacy again: no release", r == b"", repr(r))

# --- XTWINOPS size reports ---------------------------------------------------------------------
r = sent(lambda: k.write(b"\x1b[18t"))
check("CSI 18 t: text area in cells", r == b"\x1b[8;2;10t", repr(r))
r = sent(lambda: k.write(b"\x1b[14t"))
check("CSI 14 t: text area in pixels", r == b"\x1b[4;%d;%dt" % (2 * CH, 10 * CW), repr(r))

print("PASS" if not errors else f"FAIL: {errors}")
sys.exit(0 if not errors else 1)
