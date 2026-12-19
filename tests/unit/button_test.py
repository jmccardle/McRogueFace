"""#730 (plan-730 §1.2): mcrfpy.Button.

A left press and release over the button activates it (on_toggle(toggled) for a toggle button,
then on_press()); the press captures; on_click runs first and a truthy return for the press means
no activation; a press on a Button leaves the keyboard focus where it is; colours by state from
the theme, read live. Driven with automation; colours read from screenshots.
"""
import atexit
import gc
import os
import shutil
import sys
import tempfile
import weakref

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "regression"))
import _png  # noqa: E402
import mcrfpy  # noqa: E402
from mcrfpy import automation  # noqa: E402

errors = []
TMP = tempfile.mkdtemp(prefix="mcrf730_btn_")
atexit.register(shutil.rmtree, TMP, True)


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


theme = mcrfpy.theme
saved = theme.copy()
theme.button_bg = (10, 20, 30, 255)
theme.button_bg_hover = (40, 50, 60, 255)
theme.button_bg_pressed = (70, 80, 90, 255)
theme.button_bg_toggled = (100, 110, 120, 255)
theme.button_icon = (255, 255, 255)
theme.button_icon_toggled = (255, 255, 0)
theme.tooltip_delay = 100.0   # no tooltip in this test

sc = mcrfpy.Scene("t730_button")
mcrfpy.current_scene = sc
_n = [0]


def shot():
    _n[0] += 1
    path = os.path.join(TMP, f"s{_n[0]}.png")
    automation.screenshot(path)
    return _png.read_png(path)


def px(img, x, y):
    w, h, ch, data = img
    i = (int(y) * w + int(x)) * ch
    return tuple(data[i:i + 3])


presses = []
toggles = []
b = mcrfpy.Button(pos=(100, 100), icon="\u2715", on_press=lambda: presses.append(1))
sc.children.append(b)
CORNER = (b.x + 2, b.y + 2)
CENTRE = (b.x + b.w / 2, b.y + b.h / 2)

# ---- the type --------------------------------------------------------------------------------
check(isinstance(b, mcrfpy.Drawable) and sc.children[0] is b, "Button is a Drawable; identity")
check(b.w >= b.h > 2 * theme.padding, f"size=None fits the icon plus padding, at least square: {b.w}x{b.h}")
check(b.icon == "\u2715" and b.tooltip is None and not b.toggle and not b.toggled, "defaults")
check("Button" in repr(b), repr(b))
try:
    b.icon = "a\nb"
    check(False, "a control character in icon raises ValueError")
except ValueError:
    check(True, "a control character in icon raises ValueError")
big = mcrfpy.Button(icon="\u2715", font_size=40)
check(big.h > b.h, f"font_size enlarges the fitted size: {big.h} vs {b.h}")
fixed = mcrfpy.Button(icon="x", size=(80, 30))
check((fixed.w, fixed.h) == (80, 30), "an explicit size is kept")

# ---- colours by state ------------------------------------------------------------------------
automation.moveTo((5, 5))
img = shot()
check(px(img, *CORNER) == (10, 20, 30), f"button_bg: {px(img, *CORNER)}")
automation.moveTo(CENTRE)
img = shot()
check(b.hovered and px(img, *CORNER) == (40, 50, 60), f"hovered: button_bg_hover: {px(img, *CORNER)}")
automation.mouseDown()
img = shot()
check(b.pressed and px(img, *CORNER) == (70, 80, 90), f"pressed: button_bg_pressed: {px(img, *CORNER)}")
check(presses == [], "a press alone does not activate")
automation.mouseUp()
check(presses == [1] and not b.pressed, f"the release over it activates: {presses}")

# ---- press, drag out, release: no activation -------------------------------------------------
automation.mouseDown()
automation.moveTo((5, 5))
img = shot()
check(px(img, *CORNER) != (70, 80, 90), "dragged off: not drawn pressed")
automation.mouseUp()
check(presses == [1], "a release elsewhere does not activate")

# ---- right click, on_click first -------------------------------------------------------------
automation.click(CENTRE, button="right")
check(presses == [1], "a right click does not activate")
clicks = []
b.on_click = lambda pos, btn, act: clicks.append(act) or True
automation.click(CENTRE)
check(presses == [1] and len(clicks) == 2, f"a truthy on_click means no activation: {clicks}")
b.on_click = lambda pos, btn, act: clicks.append(act)
automation.click(CENTRE)
check(presses == [1, 1], "a falsy on_click still activates")
b.on_click = None

# ---- toggle ----------------------------------------------------------------------------------
order = []
t = mcrfpy.Button(pos=(200, 100), icon="\u25d0", toggled_icon="\u25cb", toggle=True,
                  on_toggle=lambda on: order.append(("toggle", on)), on_press=lambda: order.append("press"))
sc.children.append(t)
TC = (t.x + t.w / 2, t.y + t.h / 2)
automation.click(TC)
check(t.toggled is True and order == [("toggle", True), "press"], f"a toggle flips, on_toggle then on_press: {order}")
automation.moveTo((5, 5))
img = shot()
check(px(img, t.x + 2, t.y + 2) == (100, 110, 120), f"toggled: button_bg_toggled: {px(img, t.x + 2, t.y + 2)}")
t.toggled = False
check(order == [("toggle", True), "press"], "setting toggled does not call on_toggle")
automation.click(TC)
check(order[-2:] == [("toggle", True), "press"] and t.toggled, "toggles again")

# ---- a press on a Button leaves the focus where it is ----------------------------------------
ti = mcrfpy.TextInput(pos=(100, 200))
sc.children.append(ti)
automation.click((ti.x + 10, ti.y + ti.h / 2))
check(sc.focused is ti, "the TextInput is focused")
automation.typewrite("ab")
automation.click(CENTRE)
check(sc.focused is ti, f"clicking a Button keeps the focus: {sc.focused}")
automation.typewrite("c")
check(ti.text == "abc", f"and typing still goes to the TextInput: {ti.text!r}")
automation.click((600, 500))
check(sc.focused is None, "a press on nothing still clears it")

# ---- the theme is read live ------------------------------------------------------------------
theme.button_bg = (1, 2, 3, 255)
automation.moveTo((5, 5))
img = shot()
check(px(img, *CORNER) == (1, 2, 3), f"a theme change shows at once: {px(img, *CORNER)}")
own = mcrfpy.Theme()
own.button_bg = (200, 0, 0, 255)
b.theme = own
img = shot()
check(px(img, *CORNER) == (200, 0, 0) and b.theme is own, "theme= is used instead of mcrfpy.theme")
b.theme = None

# ---- cycles through C++ are collected (#441) --------------------------------------------------


def collected(build):
    """build() makes a cycle that runs through C++ (a callback closing over its own widget,
    built in a function so the closure holds a cell, not a global) and returns a weakref to
    a member. Only the cycle collector can free it."""
    r = build()
    gc.collect()
    return r() is None


def button_press():
    c = mcrfpy.Button(icon="x")
    c.on_press = lambda: c
    return weakref.ref(c)


def button_toggle():
    c = mcrfpy.Button(icon="x", toggle=True)
    c.on_toggle = lambda on: c
    return weakref.ref(c)


def button_in_frame():
    fr = mcrfpy.Frame()
    b = mcrfpy.Button(icon="x")
    b.on_press = lambda: fr
    fr.children.append(b)
    return weakref.ref(fr)


check(collected(button_press), "a Button in a cycle through on_press is collected")
check(collected(button_toggle), "a Button in a cycle through on_toggle is collected")
check(collected(button_in_frame), "a Frame holding a Button whose on_press refers to the Frame is collected")

theme.update(saved)
if errors:
    print(f"FAIL: {len(errors)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
