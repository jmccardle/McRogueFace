"""#730 (plan-730 §1.5): mcrfpy.ScrollView, a Frame whose children are scrolled and clipped.

`scroll` (writable, clamped to the content), read-only `content_size`, `scroll_to(drawable)`,
the wheel scrolls when it can and passes otherwise (nested views chain), scrollbars ("auto",
"always", "never") whose thumb a left drag moves (captured); children are hit-tested where they
are drawn, and a press on a scrollbar never reaches the child under it.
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
TMP = tempfile.mkdtemp(prefix="mcrf730_sv_")
atexit.register(shutil.rmtree, TMP, True)


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


theme = mcrfpy.theme
saved = theme.copy()
theme.scrollbar = (0, 0, 255, 255)
theme.scrollbar_thumb = (255, 255, 0, 255)

sc = mcrfpy.Scene("t730_scrollview")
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


sv = mcrfpy.ScrollView(pos=(100, 100), size=(200, 150), fill_color=(0, 0, 0, 255))
sc.children.append(sv)
rows = []
clicked = []
for i in range(10):
    f = mcrfpy.Frame(pos=(0, i * 50), size=(400, 50), fill_color=(20 * i, 100, 0, 255))
    f.on_click = (lambda n: (lambda pos, b, a: (a == mcrfpy.InputState.PRESSED and clicked.append(n)) or True))(i)
    sv.children.append(f)
    rows.append(f)

# ---- the type --------------------------------------------------------------------------------
check(isinstance(sv, mcrfpy.Frame) and isinstance(sv, mcrfpy.ScrollView), "ScrollView is a Frame")
check(sc.children[0] is sv and rows[3].parent is sv, "identity; children's parent")
check(sv.clip_children, "children are clipped")
check(tuple(sv.content_size) == (400, 500), f"content_size is the children's extent: {tuple(sv.content_size)}")
check(tuple(sv.scroll) == (0, 0) and sv.scrollbars == "auto", "defaults")
check("ScrollView" in repr(sv), repr(sv))
try:
    sv.scrollbars = "sometimes"
    check(False, "an unknown scrollbars mode raises ValueError")
except ValueError:
    check(True, "an unknown scrollbars mode raises ValueError")

# ---- scroll is clamped -----------------------------------------------------------------------
sv.scroll = (50, 120)
check(tuple(sv.scroll) == (50, 120), "scroll is writable")
sv.scroll = (-10, 10000)
mx = sv.max_scroll
check(tuple(sv.scroll) == (0, mx.y) and mx.x > 0 and mx.y > 0, f"clamped to [0, max_scroll]: {tuple(sv.scroll)} max={tuple(mx)}")
sv.scroll = (0, 0)

# ---- children are drawn and hit-tested where they are scrolled to ----------------------------
INSIDE = (150, 120)
automation.click(INSIDE)
check(clicked == [0], f"row 0 is under the pointer: {clicked}")
sv.scroll = (0, 100)
automation.click(INSIDE)
check(clicked[-1] == 2, f"scrolled by 100: row 2 is under the pointer: {clicked}")
img = shot()
check(px(img, *INSIDE) == (40, 100, 0), f"and drawn there: {px(img, *INSIDE)}")
automation.click((150, 300))
check(clicked[-1] == 2, "rows scrolled outside the view are clipped from the hit-test too")

# ---- the wheel -------------------------------------------------------------------------------
sv.scroll = (0, 0)
outer_scrolls = []
holder = mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=(0, 0, 0, 0))
holder.on_scroll = lambda pos, delta: outer_scrolls.append(delta.y)
sc.children.remove(sv)
holder.children.append(sv)
sc.children.append(holder)
automation.scroll(-1, (INSIDE[0], INSIDE[1]))
check(sv.scroll.y > 0 and outer_scrolls == [], f"wheel down scrolls the content and is consumed: {tuple(sv.scroll)}")
automation.scroll(5, (INSIDE[0], INSIDE[1]))
check(sv.scroll.y == 0, "wheel up scrolls back to the top")
automation.scroll(1, (INSIDE[0], INSIDE[1]))
check(sv.scroll.y == 0 and len(outer_scrolls) == 1, f"at the top the wheel passes to the ancestors: {outer_scrolls}")
automation.scroll(-1, (INSIDE[0], INSIDE[1]), horizontal=True)
check(sv.scroll.x == 0, "horizontal wheel left at 0 passes")
automation.scroll(1, (INSIDE[0], INSIDE[1]), horizontal=True)
check(sv.scroll.x > 0, f"horizontal wheel right scrolls right: {tuple(sv.scroll)}")
sv.scroll = (0, 0)

# ---- nested views chain ----------------------------------------------------------------------
inner = mcrfpy.ScrollView(pos=(0, 0), size=(150, 40))
inner.children.append(mcrfpy.Frame(pos=(0, 0), size=(100, 80)))
rows[0].children.append(inner)
automation.scroll(-1, (120, 110))
check(inner.scroll.y > 0 and sv.scroll.y == 0, "the inner view scrolls first")
automation.scroll(-5, (120, 110))
automation.scroll(-1, (120, 110))
check(sv.scroll.y > 0, f"at its end the wheel goes on to the outer view: inner={tuple(inner.scroll)} outer={tuple(sv.scroll)}")
rows[0].children.remove(inner)
sv.scroll = (0, 0)

# ---- scrollbars ------------------------------------------------------------------------------
img = shot()
bar_x = sv.x + sv.w - 2
check(px(img, bar_x, sv.y + 4) == (255, 255, 0), f"auto: the vertical thumb at the top: {px(img, bar_x, sv.y + 4)}")
check(px(img, bar_x, sv.y + sv.h - 20) == (0, 0, 255), f"and the track below it: {px(img, bar_x, sv.y + sv.h - 20)}")
n_before = len(clicked)
automation.mouseDown((bar_x, sv.y + 4))
automation.moveTo((bar_x, sv.y + 60))
automation.mouseUp()
check(sv.scroll.y > 0, f"dragging the thumb scrolls: {tuple(sv.scroll)}")
check(len(clicked) == n_before, "a press on the scrollbar does not reach the row under it")
sv.scroll = (0, 0)
sv.scrollbars = "never"
img = shot()
check(px(img, bar_x, sv.y + 4) != (255, 255, 0), "never: no scrollbar")
short = mcrfpy.ScrollView(pos=(400, 100), size=(100, 100), fill_color=(0, 0, 0, 255))
short.children.append(mcrfpy.Frame(size=(50, 50)))
sc.children.append(short)
img = shot()
check(px(img, 400 + 98, 104) == (0, 0, 0), "auto: content that fits shows no scrollbar")
short.scrollbars = "always"
img = shot()
check(px(img, 400 + 98, 104) == (255, 255, 0), "always: shown anyway (the thumb fills the track)")

# ---- scroll_to -------------------------------------------------------------------------------
sv.scrollbars = "auto"
sv.scroll_to(rows[7])
check(sv.scroll.y <= 350 and sv.scroll.y + sv.h >= 400, f"scroll_to reveals the drawable: {tuple(sv.scroll)}")
s = tuple(sv.scroll)
sv.scroll_to(rows[7])
check(tuple(sv.scroll) == s, "an already visible drawable does not move the view")
try:
    sv.scroll_to(mcrfpy.Frame())
    check(False, "scroll_to of a drawable not in the view raises ValueError")
except ValueError:
    check(True, "scroll_to of a drawable not in the view raises ValueError")

# ---- constructor scroll, cycles --------------------------------------------------------------
v2 = mcrfpy.ScrollView(size=(50, 50), scroll=(0, 10), children=[mcrfpy.Frame(size=(50, 200))])
check(tuple(v2.scroll) == (0, 10), f"scroll= in the constructor (after children): {tuple(v2.scroll)}")
def collected(build):
    """build() makes a cycle that runs through C++ (a callback closing over its own widget,
    built in a function so the closure holds a cell, not a global) and returns a weakref to
    a member. Only the cycle collector can free it."""
    r = build()
    gc.collect()
    return r() is None


def scrollview_own():
    c = mcrfpy.ScrollView(size=(10, 10))
    c.on_scroll = lambda *a: c
    return weakref.ref(c)


def scrollview_child():
    sv = mcrfpy.ScrollView(size=(10, 10))
    f = mcrfpy.Frame()
    sv.children.append(f)
    f.on_click = lambda *a: sv
    return weakref.ref(sv)


check(collected(scrollview_own), "a ScrollView in a cycle through its on_scroll is collected")
check(collected(scrollview_child), "a ScrollView in a cycle through a child's callback is collected")

theme.update(saved)
# ---- the scroll follows the content and the viewport (#730 review: clamped where they change) --
host = mcrfpy.Frame(pos=(400, 300), size=(220, 170), fill_color=(0, 0, 0, 255), cache_subtree=True)
sc.children.append(host)
sv2 = mcrfpy.ScrollView(pos=(10, 10), size=(200, 150), fill_color=(0, 0, 0, 255), scrollbars="never")
host.children.append(sv2)
tall = mcrfpy.Frame(pos=(0, 0), size=(200, 600), fill_color=(0, 0, 200, 255))
tall.children.append(mcrfpy.Frame(pos=(0, 0), size=(200, 20), fill_color=(250, 0, 0, 255)))   # the top
sv2.children.append(tall)
sv2.scroll = (0, 450)
shot()
tall.h = 300                     # the content shrinks under the scroll: max is now 150
img = shot()
check(tuple(sv2.scroll) == (0, 150), f"the scroll is clamped to the shrunk content: {tuple(sv2.scroll)}")
check(px(img, 420, 315) == (0, 0, 200), f"drawn at the clamped offset (blue body): {px(img, 420, 315)}")
tall.h = 100                     # shorter than the view: back to the top
img = shot()
check(tuple(sv2.scroll) == (0, 0) and px(img, 420, 315) == (250, 0, 0),
      f"content shorter than the view: scroll 0, its top shown: {tuple(sv2.scroll)} {px(img, 420, 315)}")
tall.h = 600
sv2.scroll = (0, 450)
sv2.h = 300                      # a taller viewport: max is 300
check(tuple(sv2.scroll) == (0, 300), f"resizing the view clamps at once: {tuple(sv2.scroll)}")
sc.children.remove(host)

if errors:
    print(f"FAIL: {len(errors)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
