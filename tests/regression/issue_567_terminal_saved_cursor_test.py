"""#567: TerminalLayer placed drawing leaves the program's saved cursor (DECSC/DECRC) and REP alone.

Placed drawing (set, fill, fill_rect, print(pos=), clear_line) used to wrap itself in DECSC/DECRC
(ESC 7 / ESC 8), the single slot a running program also uses: a program that saved its cursor,
then had a HUD cell drawn, restored to the HUD's position instead of its own. REP (CSI b) after a
placement repeated the placed character instead of the program's last one.
"""
import os
import sys

import mcrfpy

fails = []


def check(name, cond, msg=""):
    print(("PASS: " if cond else "FAIL: ") + name + ("" if cond else " " + msg))
    if not cond:
        fails.append(name)


TEX = mcrfpy.Texture.from_font(mcrfpy.Font("assets/McRogueFaceMono-Regular.ttf"), 16)
AT = TEX.index("@")


def term():
    out = []
    return mcrfpy.TerminalLayer(texture=TEX, grid_size=(20, 6), on_output=out.append), out


def lines(t):
    return t.screen_text().split("\n")


def char_at(t, x, y):
    return (lines(t)[y] + " " * 20)[x]


DRAWS = {
    "set": lambda t: t.set((0, 0), AT),
    "fill_rect": lambda t: t.fill_rect((0, 5), (20, 1), AT),
    "print(pos=)": lambda t: t.print("HUD", pos=(16, 0)),
    "clear_line": lambda t: t.clear_line(5),
}

# The issue's repro, for every placed-drawing path: ESC 7 at (4,1), move away, the game draws,
# ESC 8 must land at (4,1).
for name, draw in DRAWS.items():
    t, _ = term()
    t.write(b"\x1b[2;5H\x1b7\x1b[5;15H")
    draw(t)
    t.write(b"\x1b8S")
    check(f"{name}: DECRC after a placement lands where the program saved",
          char_at(t, 4, 1) == "S" and t.cursor == (5, 1), f"cursor {t.cursor}, rows {lines(t)}")

# CSI s / CSI u (SCOSC/SCORC) use the same slot when DECLRMM is off.
t, _ = term()
t.write(b"\x1b[3;8H\x1b[s\x1b[6;1H")
t.set((0, 0), AT)
t.write(b"\x1b[uS")
check("CSI u after a placement lands where CSI s saved", char_at(t, 7, 2) == "S", f"{lines(t)}")

# A placement while the program is inside a sequence is queued and applied when it completes;
# the program's saved cursor survives that path too.
t, _ = term()
t.write(b"\x1b[2;5H\x1b7\x1b[5;15H\x1b[1")
t.set((0, 0), AT)
t.write(b"m\x1b8S")
check("queued placement: DECRC lands where the program saved",
      char_at(t, 4, 1) == "S" and t.at(0, 0) == AT, f"{lines(t)}")

# The program never saved: DECRC goes home, as it does without the draw.
t, _ = term()
t.write(b"\x1b[3;7H")
t.set((19, 5), AT)
t.write(b"\x1b8Q")
check("no program save: DECRC after a placement goes home, as without it",
      char_at(t, 0, 0) == "Q" and t.cursor == (1, 0), f"cursor {t.cursor}, rows {lines(t)}")

# REP repeats the program's last character, not the placed one.
t, _ = term()
t.write(b"\x1b[2;1HX")
t.set((10, 4), AT)
t.print("zz", pos=(0, 5))
t.write(b"\x1b[2b")
check("REP after a placement repeats the program's character", lines(t)[1].startswith("XXX"), f"{lines(t)}")

# The placement itself still draws where it was asked, and the cursor is back.
t, _ = term()
t.write(b"\x1b[4;4H")
t.print("ok", pos=(10, 2))
check("the placed text is drawn", lines(t)[2][10:12] == "ok", f"{lines(t)}")
check("the cursor is back where the program left it", t.cursor == (3, 3), f"{t.cursor}")

if fails:
    print(f"FAILED {len(fails)}: {fails}")
    sys.exit(1)
print("PASS")
sys.exit(0)
