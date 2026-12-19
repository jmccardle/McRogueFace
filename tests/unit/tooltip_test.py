"""#730 (plan-730 §6.2, decision D3): a Button's tooltip, and the WidgetClock.

The tooltip shows after theme.tooltip_delay seconds of hover, timed on the WidgetClock, which
step() advances headless (this test is the clock's gate): no Timer, no time-based input. It is
drawn in the popup layer of the button's root (for a scene: after its elements, in screenshots,
not in children or find()), below the pointer and kept inside the root. Leaving, a press, the
wheel, hiding or removing the button takes it away.
"""
import atexit
import os
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "regression"))
import _png  # noqa: E402
import mcrfpy  # noqa: E402
from mcrfpy import automation  # noqa: E402

errors = []
TMP = tempfile.mkdtemp(prefix="mcrf730_tip_")
atexit.register(shutil.rmtree, TMP, True)


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


TIP_BG = (250, 0, 250)
theme = mcrfpy.theme
saved = theme.copy()
theme.tooltip_bg = TIP_BG + (255,)
theme.tooltip_text = (0, 0, 0)
theme.tooltip_delay = 0.5

sc = mcrfpy.Scene("t730_tooltip")
mcrfpy.current_scene = sc
b = mcrfpy.Button(pos=(100, 100), icon="\u2398", tooltip="Copy")
sc.children.append(b)
CENTRE = (int(b.x + b.w / 2), int(b.y + b.h / 2))
W, H = mcrfpy.window.game_resolution
_n = [0]


def shot():
    _n[0] += 1
    path = os.path.join(TMP, f"s{_n[0]}.png")
    automation.screenshot(path)
    return _png.read_png(path)


def tip_pixels(img):
    """(count, min x, min y, max x, max y) of the tooltip's background colour."""
    w, h, ch, data = img
    n, x0, y0, x1, y1 = 0, w, h, -1, -1
    for y in range(0, h, 2):
        row = y * w
        for x in range(0, w, 2):
            i = (row + x) * ch
            if tuple(data[i:i + 3]) == TIP_BG:
                n += 1
                x0, y0, x1, y1 = min(x0, x), min(y0, y), max(x1, x), max(y1, y)
    return n, x0, y0, x1, y1


# ---- the delay, on the WidgetClock -----------------------------------------------------------
automation.moveTo((5, 5))
mcrfpy.step(0.1)
automation.moveTo(CENTRE)
check(b.hovered and not b.tooltip_shown, "hovered, not shown yet")
mcrfpy.step(0.3)
check(not b.tooltip_shown, "not after 0.3 s")
mcrfpy.step(0.3)
check(b.tooltip_shown, "shown after 0.6 s of hover (step() advances the widget clock)")
img = shot()
n, x0, y0, x1, y1 = tip_pixels(img)
check(n > 20, f"drawn in the screenshot: {n} pixels")
check(y0 > CENTRE[1] and abs(x0 - CENTRE[0]) <= 2, f"below the pointer: top-left ({x0}, {y0}), pointer {CENTRE}")
check(len(sc.children) == 1 and sc.children[0] is b, "not in the scene's children")
check(mcrfpy.find("Copy") is None, "not found by find()")

# ---- leaving hides it ------------------------------------------------------------------------
automation.moveTo((5, 5))
check(not b.tooltip_shown, "leaving hides it")
img = shot()
check(tip_pixels(img)[0] == 0, "and it is gone from the screen")

# ---- a press hides it; the wheel hides it ----------------------------------------------------
automation.moveTo(CENTRE)
mcrfpy.step(0.6)
check(b.tooltip_shown, "shown again")
automation.mouseDown()
check(not b.tooltip_shown, "a press hides it")
automation.mouseUp()
automation.moveTo((5, 5))
automation.moveTo(CENTRE)
mcrfpy.step(0.6)
automation.scroll(1, CENTRE)
check(not b.tooltip_shown, "the wheel hides it")

# ---- delay 0 shows at once -------------------------------------------------------------------
theme.tooltip_delay = 0.0
automation.moveTo((5, 5))
automation.moveTo(CENTRE)
check(b.tooltip_shown, "tooltip_delay = 0 shows it on entering")
theme.tooltip_delay = 0.5

# ---- hidden or removed under a still pointer -------------------------------------------------
b.visible = False
mcrfpy.step(0.05)
check(not b.tooltip_shown, "hiding the button takes its tooltip away at the next tick")
b.visible = True
automation.moveTo((5, 5))
automation.moveTo(CENTRE)
mcrfpy.step(0.6)
check(b.tooltip_shown, "shown again")
sc.children.remove(b)
mcrfpy.step(0.05)
check(not b.tooltip_shown, "removing the button takes it away")
img = shot()
check(tip_pixels(img)[0] == 0, "and it is gone from the screen")

# ---- kept inside the root --------------------------------------------------------------------
corner = mcrfpy.Button(icon="\u25b6", tooltip="Run the whole program now")
corner.x = W - corner.w
corner.y = H - corner.h
sc.children.append(corner)
cc = (int(corner.x + corner.w / 2), int(corner.y + corner.h / 2))
automation.moveTo((5, 5))
automation.moveTo(cc)
mcrfpy.step(0.6)
check(corner.tooltip_shown, "the corner button's tooltip shows")
img = shot()
n, x0, y0, x1, y1 = tip_pixels(img)
check(n > 20 and x1 < W and y1 < cc[1] and x0 >= 0, f"flipped above and shifted left to stay inside: ({x0},{y0})-({x1},{y1})")

# ---- a destroyed button takes it away --------------------------------------------------------
sc.children.remove(corner)
del corner
img = shot()
check(tip_pixels(img)[0] == 0, "a destroyed button's tooltip is gone")

# ---- no tooltip, no clock --------------------------------------------------------------------
plain = mcrfpy.Button(pos=(300, 300), icon="x")
sc.children.append(plain)
automation.moveTo((305, 305))
mcrfpy.step(1.0)
check(not plain.tooltip_shown, "a button without a tooltip shows none")
plain.tooltip = "Now"
automation.moveTo((5, 5))
automation.moveTo((305, 305))
mcrfpy.step(0.6)
check(plain.tooltip_shown, "setting tooltip later works")
plain.tooltip = None
check(not plain.tooltip_shown, "setting it to None hides it")

theme.update(saved)
if errors:
    print(f"FAIL: {len(errors)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
