"""#730 (plan-730 §1.4, §6.4, §6.5, decision D4): mcrfpy.Panel, a titled window.

A left press on the title bar focuses the panel and hands the keyboard to focus_target, raises
it, and a drag moves it; a right click on the title bar toggles minimized (no double-click, no
timing); the close button calls on_close (truthy keeps the panel, else it hides); title-bar
colours show focus, read live from the theme. The same class on the engine overlay is
panel_native_test.py (test hooks).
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
TMP = tempfile.mkdtemp(prefix="mcrf730_panel_")
atexit.register(shutil.rmtree, TMP, True)


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


theme = mcrfpy.theme
saved = theme.copy()
theme.title_bg = (10, 20, 30, 255)
theme.title_bg_focused = (40, 80, 120, 255)
theme.panel_bg = (5, 5, 5, 255)
theme.tooltip_delay = 100.0

sc = mcrfpy.Scene("t730_panel")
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


minimized_log = []
p = mcrfpy.Panel(pos=(100, 100), size=(300, 200), title="Log", on_minimize=minimized_log.append)
sc.children.append(p)
ta = mcrfpy.TextArea(pos=(4, 4), size=(200, 100), parent=p.content)
p.focus_target = ta
TH = p.title_height
BAR = (p.x + 150, p.y + TH / 2)         # an empty spot of the title bar
BODY = (p.x + 250, p.y + TH + 150)      # the body, away from the TextArea

# ---- the type --------------------------------------------------------------------------------
check(isinstance(p, mcrfpy.Drawable) and sc.children[0] is p, "Panel is a Drawable; identity")
check(isinstance(p.content, mcrfpy.Frame) and p.content is p.content, "content is a Frame, one wrapper")
check(p.content.parent is p and ta.parent is p.content, "content's parent is the panel")
check((p.content.y, p.content.w, p.content.h) == (TH, 300, 200 - TH),
      f"content fills the panel below the title bar: {p.content.y}, {p.content.w}x{p.content.h}")
check(p.content.clip_children, "content clips its children")
check(p.closable and p.minimizable and not p.minimized and p.buttons == (), "defaults")
check("Panel" in repr(p) and "Log" in repr(p), repr(p))
check(p.focus_target is ta, "focus_target")
try:
    p.focus_target = mcrfpy.Frame(parent=sc)
    check(False, "a focus_target attached outside the panel raises ValueError")
except ValueError:
    check(True, "a focus_target attached outside the panel raises ValueError")
sc.children.remove(sc.children[-1])
try:
    p.title = "a\nb"
    check(False, "a control character in the title raises ValueError")
except ValueError:
    check(True, "a control character in the title raises ValueError")
check(p.title == "Log", f"a rejected title leaves the old one: {p.title!r}")
_b = mcrfpy.Button(icon="x")
try:
    _b.icon = "a\nb"
except ValueError:
    pass
check(_b.icon == "x", f"a rejected Button icon leaves the old one: {_b.icon!r}")

# ---- title bar colour shows focus ------------------------------------------------------------
automation.moveTo((5, 5))
img = shot()
check(px(img, *BAR) == (10, 20, 30) and not p.focus_within, f"unfocused: title_bg {px(img, *BAR)}")

# ---- left click on the title bar: focus to the target, raise --------------------------------
other = mcrfpy.Panel(pos=(350, 150), size=(200, 150), title="Other")
sc.children.append(other)
check(other.z_index > p.z_index, "the second panel starts on top")
automation.click(BAR)
check(sc.focused is ta, f"a click on the title bar sends the focus to focus_target: {sc.focused}")
check(p.focus_within and p.z_index > other.z_index, f"focus_within, raised: {p.z_index} vs {other.z_index}")
img = shot()
check(px(img, *BAR) == (40, 80, 120), f"focused: title_bg_focused {px(img, *BAR)}")
automation.typewrite("hi")
check(ta.text == "hi", f"keys go to the target: {ta.text!r}")
theme.title_bg_focused = (90, 10, 10, 255)
img = shot()
check(px(img, *BAR) == (90, 10, 10), "the theme is read live")
automation.click((other.x + 100, other.y + 10))
check(not p.focus_within and other.z_index > p.z_index, "clicking the other panel takes focus and raises it")
check(sc.focused is other, "with no focus_target the panel itself holds the focus")

# ---- any left press inside a panel raises it, even one a child consumes (#730 review, C) -----
ta_at = (p.x + p.content.x + ta.x + 40, p.y + p.content.y + ta.y + 20)
ta_clicks = []
ta.on_click = lambda pos, btn, act: ta_clicks.append(act) or None   # observe; the TextArea still acts
automation.click(ta_at)
check(p.z_index > other.z_index, f"a press the TextArea in the content consumes raises its panel: {p.z_index} vs {other.z_index}")
check(sc.focused is ta and len(ta_clicks) == 2, f"and the TextArea still got the press (focus, on_click): {sc.focused} {ta_clicks}")
ta.on_click = None
pressed = []
extra_btn = mcrfpy.Button(icon="+", on_press=lambda: pressed.append(1))
other.buttons = (extra_btn,)
btn_at = (other.x + extra_btn.x + extra_btn.w / 2, other.y + extra_btn.y + extra_btn.h / 2)
p.z_index = other.z_index + 1   # p on top, whatever came before
automation.click(btn_at)
check(other.z_index > p.z_index, "a press a title-bar button consumes raises its panel")
check(pressed == [1], "and the button is still pressed")
body_free = (p.x + 230, p.y + TH + 150)   # the body, clear of the TextArea and of `other`
automation.click(body_free)
check(p.z_index > other.z_index and sc.focused is ta, "a press on the body background raises it too")
other.raise_on_press = False
automation.click(btn_at)
check(p.z_index > other.z_index and pressed == [1, 1], "raise_on_press=False: a child's press does not raise")
other.raise_on_press = True
other.buttons = ()
automation.click((other.x + 100, other.y + 10))

# ---- drag by the title bar -------------------------------------------------------------------
x0, y0 = p.x, p.y
automation.mouseDown(BAR)
automation.moveTo((BAR[0] + 40, BAR[1] + 25))
automation.mouseUp()
check((p.x, p.y) == (x0 + 40, y0 + 25), f"a title-bar drag moves the panel: {(p.x, p.y)}")
BAR = (p.x + 150, p.y + TH / 2)
BODY = (p.x + 250, p.y + TH + 150)
x0, y0 = p.x, p.y
automation.mouseDown(BODY)
automation.moveTo((BODY[0] + 30, BODY[1] + 30))
automation.mouseUp()
check((p.x, p.y) == (x0, y0), "a drag on the body does not move it")

# ---- right click on the title bar: minimize / restore (no timing) ----------------------------
automation.click(BAR)   # focus inside (the target)
check(sc.focused is ta, "focused again")
automation.click(BAR, button="right")
check(p.minimized and p.h == TH and minimized_log == [True], f"right click minimizes: h={p.h} log={minimized_log}")
check(p.content.visible is False and p.expanded_size.y == 200, "content hidden; expanded_size kept")
check(sc.focused is p, f"the focus left the hidden target for the panel: {sc.focused}")
automation.click(BAR, button="right")
check(not p.minimized and p.h == 200 and minimized_log == [True, False], "a second right click restores")
check(sc.focused is ta, f"restoring hands the focus back to focus_target: {sc.focused}")
automation.click(BAR, button="right")
automation.click(BAR, button="right")
check(not p.minimized and minimized_log[-2:] == [True, False], "two quick right clicks are two toggles (D4)")

holder_clicks = []
holder = mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=(0, 0, 0, 0))
holder.on_click = lambda pos, b, a: holder_clicks.append((b, a))
sc.children.insert(0, holder)
automation.click(BODY, button="right")
check(not p.minimized and len(holder_clicks) == 0,
      "a right click on the body does not minimize (and the panel is no ancestor of the holder)")
sc.children.remove(p)
holder.children.append(p)
automation.click(BODY, button="right")
check(not p.minimized and mcrfpy.MouseButton.RIGHT in [b for b, a in holder_clicks],
      f"a right click on the body passes to the ancestors: {holder_clicks}")
holder.children.remove(p)
sc.children.remove(holder)
sc.children.append(p)

# ---- minimize and close buttons --------------------------------------------------------------
closes = []
p.on_close = lambda: closes.append(1) or True
CLOSE = (p.x + p.w - 6, p.y + TH / 2)
automation.click(CLOSE)
check(closes == [1] and p.visible, "close button: on_close() truthy keeps the panel")
p.on_close = lambda: closes.append(2)
automation.click(CLOSE)
check(closes == [1, 2] and not p.visible, "falsy on_close: the panel hides")
p.visible = True
p.on_close = None
p.close()
check(not p.visible, "close() with no on_close hides it")
p.visible = True
automation.click((p.x + p.w - TH - 6, p.y + TH / 2))
check(p.minimized, "the minimize button minimizes")
automation.click((p.x + p.w - TH - 6, p.y + TH / 2))
check(not p.minimized, "and restores")
p.minimized = True
check(p.minimized and minimized_log[-1] is True, "minimized is writable and reports the change")
p.minimized = False

# ---- caller's title-bar buttons --------------------------------------------------------------
pressed = []
extra = mcrfpy.Button(icon="\u2398", on_press=lambda: pressed.append(1))
p.buttons = (extra,)
check(p.buttons == (extra,) and extra.parent is p, "buttons move into the panel")
automation.click((extra.global_position.x + extra.w / 2, extra.global_position.y + extra.h / 2))
check(pressed == [1], "a caller's button works in the title bar")
p.minimized = True
check(not extra.visible, "minimized hides the caller's buttons")
p.minimized = False
check(extra.visible, "restoring shows them")
sc.children.append(extra)
check(p.buttons == () and extra.parent is not p, "moving a button out takes it from the panel")
sc.children.remove(extra)
try:
    p.buttons = (extra, extra)
    check(False, "a button twice raises ValueError")
except ValueError:
    check(True, "a button twice raises ValueError")

# ---- content moved out -----------------------------------------------------------------------
q = mcrfpy.Panel(size=(100, 100))
c = q.content
sc.children.append(c)
check(q.content is None and c.parent is not q, "content moved out of the panel: panel.content is None")
sc.children.remove(c)

# ---- resizable: the corner grip (native console G1) ------------------------------------------
r = mcrfpy.Panel(pos=(500, 300), size=(240, 160), title="Grip")
rta = mcrfpy.TextArea(pos=(0, 0), size=(240, 160 - r.title_height), parent=r.content)   # covers the corner
sc.children.append(r)
check(r.resizable is False, "resizable is off by default")
_th = mcrfpy.Theme()
_pp = mcrfpy.Panel(None, None, "p", True, True, False, None, (), None, None, True, _th)
check(_pp.theme is _th and _pp.resizable is False,
      "positional arguments keep their places: the 12th is theme (resizable is keyword-only, last)")
check(mcrfpy.Panel(resizable=True).resizable is True, "resizable= sets it")
corner = (r.x + r.w - 3, r.y + r.h - 3)
automation.mouseDown(corner)
automation.moveTo((corner[0] + 40, corner[1] + 30))
automation.mouseUp()
check((r.w, r.h) == (240, 160), f"not resizable: a corner drag does not resize ({r.w}, {r.h})")
r.resizable = True
check(r.resizable is True, "resizable can be turned on")
automation.mouseDown(corner)
automation.moveTo((corner[0] + 40, corner[1] + 30))
check((r.w, r.h) == (280, 190), f"a corner drag resizes, live, over the content ({r.w}, {r.h})")
automation.mouseUp()
check((r.x, r.y) == (500, 300), "the top-left corner stays")
check((r.content.w, r.content.h) == (280, 190 - r.title_height), f"the content follows ({r.content.w}, {r.content.h})")
corner = (r.x + r.w - 3, r.y + r.h - 3)
automation.mouseDown(corner)
automation.moveTo((r.x - 50, r.y - 50))
automation.mouseUp()
check(r.h >= 2 * r.title_height and r.w >= 3 * r.title_height and r.h < 190,
      f"the size stops at a minimum (title bar + one row): ({r.w}, {r.h})")
r.minimized = True
corner = (r.x + r.w - 3, r.y + r.h - 3)
w_min = r.w
automation.mouseDown(corner)
automation.moveTo((corner[0] + 50, corner[1] + 50))
automation.mouseUp()
check(r.w == w_min and r.h == r.title_height, "minimized: no grip")
r.minimized = False
try:
    r2 = mcrfpy.Panel(resizable=True)
    check(r2.resizable is True, "resizable= in the constructor")
except TypeError as e:
    check(False, f"resizable= in the constructor: {e}")
sc.children.remove(r)

# ---- cycles through C++ are collected (#441) --------------------------------------------------


def collected(build):
    """build() makes a cycle that runs through C++ (a callback closing over its own widget,
    built in a function so the closure holds a cell, not a global) and returns a weakref to
    a member. Only the cycle collector can free it."""
    r = build()
    gc.collect()
    return r() is None


def panel_callbacks():
    c = mcrfpy.Panel(title="x")
    c.on_close = lambda: c
    c.on_minimize = lambda m: c
    return weakref.ref(c)


def panel_content_child():
    c = mcrfpy.Panel(title="x")
    f = mcrfpy.Frame()
    c.content.children.append(f)
    f.on_click = lambda *a: c
    return weakref.ref(c)


def panel_button():
    c = mcrfpy.Panel(title="x")
    b = mcrfpy.Button(icon="x")
    b.on_press = lambda: c
    c.buttons = (b,)
    return weakref.ref(c)


def panel_through_scene():
    c = mcrfpy.Panel(title="x")
    f = mcrfpy.Frame()
    c.content.children.append(f)
    f.on_click = lambda *a: c
    sc.children.append(c)
    sc.children.remove(c)
    return weakref.ref(c)


check(collected(panel_callbacks), "a Panel in a cycle through on_close / on_minimize is collected")
check(collected(panel_content_child), "a Panel in a cycle through a content child's callback is collected")
check(collected(panel_button), "a Panel in a cycle through a title-bar button's on_press is collected")
check(collected(panel_through_scene), "and after a scene held and released it")

theme.update(saved)
if errors:
    print(f"FAIL: {len(errors)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
