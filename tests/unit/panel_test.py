"""#730 (plan-730 §1.4, §6.4, §6.5, decision D4): mcrfpy.Panel, a titled window.

A left press on the title bar focuses the panel and hands the keyboard to focus_target, raises
it, and a drag moves it; a right click on the title bar toggles minimized (no double-click, no
timing); the close button calls on_close (truthy keeps the panel, else it hides); title-bar
colours show focus, read live from the theme. The same class on the engine overlay is driven
through mcrfpy._native_probe (window pixels, no Python wrapper for the native panel).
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

# ---- a cycle through its callbacks is collected (#441) ---------------------------------------
c = mcrfpy.Panel(title="x")
c.on_close = lambda: c
c.on_minimize = lambda m: c
c.content.children.append(mcrfpy.Frame())
c.content.children[0].on_click = lambda *a: c
r = weakref.ref(c)
del c
gc.collect()
check(r() is None, "a Panel in a cycle through its callbacks and content is collected")

# ---- the same class on the engine overlay (native, window pixels) ----------------------------
sc2 = mcrfpy.Scene("t730_panel_overlay")
mcrfpy.current_scene = sc2
game_clicks = []
under = mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=(0, 0, 0, 0))
under.on_click = lambda pos, b, a: game_clicks.append(b)
sc2.children.append(under)
probe = mcrfpy._native_probe
probe("panel_open", 200, 200, 300, 200)
st = probe("panel_state")
th = st["title_height"]
check(st["visible"] and not st["minimized"] and not st["focus_within"], f"overlay panel opened: {st}")
automation.click((220, 200 + th / 2))
st = probe("panel_state")
check(st["focus_within"] and st["target_focused"], f"overlay: a title-bar click focuses its target: {st}")
check(game_clicks == [], "the overlay took the click, not the game")
automation.typewrite("ok")
check(probe("panel_state")["target_text"] == "ok", "overlay: keys go to the native target")
automation.mouseDown((220, 200 + th / 2))
automation.moveTo((-500, -500))
automation.mouseUp()
st = probe("panel_state")
check(st["x"] > -300 and st["y"] >= 0, f"overlay: a drag is clamped so the title bar stays reachable: {st}")
automation.mouseDown((st["x"] + 20, st["y"] + th / 2))
automation.moveTo((320, 300 + th / 2))
automation.mouseUp()
st = probe("panel_state")
check((st["x"], st["y"]) == (300, 300), f"overlay: dragged to (300, 300): {st}")
automation.click((320, 300 + th / 2), button="right")
check(probe("panel_state")["minimized"], "overlay: right click minimizes")
automation.click((320, 300 + th / 2), button="right")
check(not probe("panel_state")["minimized"], "overlay: and restores")
automation.click((300 + 300 - 6, 300 + th / 2))
check(not probe("panel_state")["visible"], "overlay: the close button hides it (no close hook)")
check(probe("panel_wrappers") == 0, "overlay: no Python wrapper was made for the native panel or its parts")
probe("panel_remove")

theme.update(saved)
if errors:
    print(f"FAIL: {len(errors)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
