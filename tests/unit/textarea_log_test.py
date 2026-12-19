"""#730 (plan-730 §3.2): TextArea(log=True), the scrollback.

The text is a private terminal in stream mode: write() feeds it (a lone \\n is sent as \\r\\n),
ANSI colour, wrap, reflow, scrollback and selection are libghostty-vt's. Colours come from the
theme by reference (palette 0-15 = theme.ansi, default fg = theme.text, default bg unset so
input_bg shows through), read live. Driven with automation; colours read from screenshots at
known cells (a full block shows its foreground, a space the background).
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
TMP = tempfile.mkdtemp(prefix="mcrf730_tal_")
atexit.register(shutil.rmtree, TMP, True)


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


FULL = "\u2588"
theme = mcrfpy.theme
saved = theme.copy()
theme.input_bg = (0, 0, 255, 255)          # opaque, so a space cell's colour is exact
theme.input_bg_focused = (0, 0, 255, 255)
theme.text = (255, 255, 255)
PAD = int(theme.padding)

sc = mcrfpy.Scene("t730_textarea_log")
mcrfpy.current_scene = sc
POS = (20, 20)
ta = mcrfpy.TextArea(log=True, pos=POS, size=(400, 200))
sc.children.append(ta)
CW, CH = int(ta.cell_size.x), int(ta.cell_size.y)
COLS = (400 - 2 * PAD) // CW
ROWS = (200 - 2 * PAD) // CH

_n = [0]


def shot():
    _n[0] += 1
    path = os.path.join(TMP, f"s{_n[0]}.png")
    automation.screenshot(path)
    return _png.read_png(path)


def cell_px(img, cx, cy):
    w, h, ch, data = img
    x = POS[0] + PAD + cx * CW + CW // 2
    y = POS[1] + PAD + cy * CH + CH // 2
    i = (y * w + x) * ch
    return tuple(data[i:i + 3])


def cell_pos(cx, cy):
    return (POS[0] + PAD + cx * CW + CW // 2, POS[1] + PAD + cy * CH + CH // 2)


def cell_right(cx, cy):
    """A point past the middle of a cell: a drag there includes the cell."""
    return (POS[0] + PAD + cx * CW + (CW * 3) // 4, POS[1] + PAD + cy * CH + CH // 2)


def rgb(c):
    return (c.r, c.g, c.b)


# ---- the type --------------------------------------------------------------------------------
check(isinstance(ta, mcrfpy.Drawable), "TextArea is a Drawable")
check(ta.log is True, "log is True")
check(sc.children[0] is ta, "identity through the scene's children")
check("TextArea" in repr(ta) and "log" in repr(ta), f"repr: {ta!r}")
check(CW > 0 and CH > 0 and COLS > 10 and ROWS > 5, f"cells {CW}x{CH}, {COLS}x{ROWS}")
check(ta.scrollback == 10000 and ta.follow_tail is True and ta.color is True, "defaults")
check(ta.theme is None, "theme None: the global theme")
try:
    ta.text = "x"
    check(False, "a log TextArea's text is read-only")
except AttributeError:
    check(True, "a log TextArea's text is read-only")
try:
    mcrfpy.TextArea(log=True, scrollback=-1)
    check(False, "scrollback=-1 raises ValueError")
except ValueError:
    check(True, "scrollback=-1 raises ValueError")

# ---- writing: lone \n returns the carriage ---------------------------------------------------
ta.write("hello\nworld")
check(ta.text == "hello\nworld", f"lone \\n starts the next line at column 0: {ta.text!r}")
ta.write(b"\r\nbytes too")
check(ta.text.splitlines()[-1] == "bytes too", f"bytes are written as they are: {ta.text!r}")
ta.write("\rBYTES")
check(ta.text.splitlines()[-1] == "BYTES too", f"a lone \\r rewrites the line: {ta.text!r}")
ta.clear()
check(ta.text == "", f"clear() empties it: {ta.text!r}")

# ---- colours by reference --------------------------------------------------------------------
ta.write("\x1b[31m" + FULL + "\x1b[0m" + FULL + " ")
img = shot()
check(cell_px(img, 0, 0) == rgb(theme.ansi[1]), f"SGR 31 is theme.ansi[1]: {cell_px(img, 0, 0)} vs {rgb(theme.ansi[1])}")
check(cell_px(img, 1, 0) == (255, 255, 255), f"plain text is theme.text: {cell_px(img, 1, 0)}")
check(cell_px(img, 2, 0) == (0, 0, 255), f"default background shows input_bg: {cell_px(img, 2, 0)}")
ansi = list(theme.ansi)
ansi[1] = mcrfpy.Color(10, 200, 30)
theme.ansi = ansi
theme.text = (200, 100, 0)
img = shot()
check(cell_px(img, 0, 0) == (10, 200, 30), f"a theme change recolours text already shown: {cell_px(img, 0, 0)}")
check(cell_px(img, 1, 0) == (200, 100, 0), f"theme.text recolours plain text: {cell_px(img, 1, 0)}")
ta.color = False
img = shot()
check(cell_px(img, 0, 0) == (200, 100, 0), f"color=False draws coloured text in theme.text: {cell_px(img, 0, 0)}")
ta.color = True
img = shot()
check(cell_px(img, 0, 0) == (10, 200, 30), f"color=True restores it: {cell_px(img, 0, 0)}")
ta.write("\x1b[38;2;255;0;0m" + FULL + "\x1b[0m")
img = shot()
check(cell_px(img, 3, 0) == (255, 0, 0), f"24-bit colour stays as written: {cell_px(img, 3, 0)}")

# a widget with its own theme ignores the global one
own = mcrfpy.Theme()
own.text = (0, 255, 255)
own.input_bg = (0, 0, 0, 255)
tb = mcrfpy.TextArea(log=True, pos=(440, 20), size=(200, 100), theme=own)
sc.children.append(tb)
tb.write(FULL)
img = shot()
w_, h_, ch_, data_ = img
bx, by = 440 + PAD + CW // 2, 20 + PAD + CH // 2
i = (by * w_ + bx) * ch_
check(tuple(data_[i:i + 3]) == (0, 255, 255), f"theme= is used instead of mcrfpy.theme: {tuple(data_[i:i+3])}")
check(tb.theme is own, "theme returns the widget's own Theme")
sc.children.remove(tb)

# ---- reflow ----------------------------------------------------------------------------------
ta.clear()
ta.write(FULL * (COLS + 2))
img = shot()
check(cell_px(img, 1, 1) == (200, 100, 0), "a long line wraps onto the next row")
ta.w = 400 + 4 * CW
img = shot()
check(cell_px(img, 1, 1) == (0, 0, 255), f"widening reflows it onto one row: {cell_px(img, 1, 1)}")
check(ta.text == FULL * (COLS + 2), "the text is unchanged by the reflow")
ta.w = 400

# ---- scrollback and follow_tail --------------------------------------------------------------
ta.clear()
for i in range(100):
    ta.write(f"line {i}\n")
check(ta.text.startswith("line 0\n"), "the history is part of text")
check(ta.scroll == 0, "at the bottom")
ta.scroll = 10
check(ta.scroll == 10, f"scroll = 10: {ta.scroll}")
ta.write("a\nb\nc\n")
check(ta.scroll == 13, f"output while scrolled back keeps the view on the same lines: {ta.scroll}")
ta.scroll = 0
ta.write("d\n")
check(ta.scroll == 0, "at the bottom, follow_tail follows")
ta.follow_tail = False
ta.write("e\nf\n")
check(ta.scroll == 2, f"follow_tail=False keeps the view where it was: {ta.scroll}")
ta.follow_tail = True
ta.scroll = 0

# the wheel: three rows a notch, and it passes at an end (to an ancestor)
passed = []
outer = mcrfpy.Frame(pos=(440, 300), size=(300, 200))
outer.on_scroll = lambda pos, delta: passed.append(delta.y) or True
tw = mcrfpy.TextArea(log=True, pos=(10, 10), size=(250, 150))
outer.children.append(tw)
sc.children.append(outer)
for i in range(50):
    tw.write(f"line {i}\n")
automation.scroll(2, (500, 360))
check(tw.scroll == 6, f"two notches up scroll back six rows: {tw.scroll}")
check(passed == [], "a wheel that scrolled is consumed")
automation.scroll(-5, (500, 360))
check(tw.scroll == 0, f"down to the bottom: {tw.scroll}")
automation.scroll(-1, (500, 360))
check(passed == [-1.0], f"at the bottom the wheel passes to the ancestor: {passed}")
sc.children.remove(outer)
automation.keyDown("pageup")
automation.keyUp("pageup")
check(ta.scroll == 0, "PageUp needs the focus")

# ---- selection, Shift+click, copy, select all ------------------------------------------------
ta.clear()
ta.write("hello world\nsecond line")
automation.moveTo(cell_pos(0, 0))
automation.dragTo(cell_right(4, 0))
check(ta.selected_text == "hello", f"a left drag selects: {ta.selected_text!r}")
check(sc.focused is ta, "a click focuses the TextArea")
automation.keyDown("shift")
automation.click(cell_right(5, 1))
automation.keyUp("shift")
check(ta.selected_text == "hello world\nsecond", f"Shift+click extends the selection: {ta.selected_text!r}")
check(ta.copy() is True, "copy() copies a selection")
check(mcrfpy.clipboard.get() == "hello world\nsecond", f"to the clipboard: {mcrfpy.clipboard.get()!r}")
mcrfpy.clipboard.set("")
automation.hotkey("ctrl", "c")
check(mcrfpy.clipboard.get() == "hello world\nsecond", f"Ctrl+C copies too: {mcrfpy.clipboard.get()!r}")
automation.hotkey("ctrl", "a")
check(ta.selected_text == "hello world\nsecond line", f"Ctrl+A selects everything: {ta.selected_text!r}")
ta.select_all()
check(ta.selected_text == "hello world\nsecond line", "select_all() too")
automation.click(cell_pos(8, 3))
check(ta.selected_text == "" and ta.copy() is False, "a plain click clears it; copy() then copies nothing")
img = shot()
# selected cells use theme.selection_bg
ta.clear()
ta.write("a  b")
ta.select_all()
theme.selection_bg = (250, 0, 250)
img = shot()
check(cell_px(img, 1, 0) == (250, 0, 250), f"selected cells use theme.selection_bg: {cell_px(img, 1, 0)}")

# PageUp/PageDown once focused
ta.clear()
for i in range(100):
    ta.write(f"line {i}\n")
automation.keyDown("pageup")
automation.keyUp("pageup")
check(ta.scroll == ROWS - 1, f"PageUp scrolls a page back: {ta.scroll} vs {ROWS - 1}")
automation.keyDown("pagedown")
automation.keyUp("pagedown")
check(ta.scroll == 0, "PageDown scrolls forward")

# ---- the Python hooks run first --------------------------------------------------------------
seen = []
ta.on_click = lambda pos, button, action: seen.append(action) or True
automation.moveTo(cell_pos(0, 0))
automation.dragTo(cell_right(4, 0))
check(ta.selected_text == "" and len(seen) == 2, f"a consuming on_click means no selection: {seen}")
ta.on_click = None

# ---- no Python objects for the parts ---------------------------------------------------------
import gc  # noqa: E402
before = len(gc.get_objects())
for _ in range(3):
    mcrfpy.TextArea(log=True, size=(100, 50)).write("x")
check(all(type(o).__name__ not in ("TerminalLayer", "GridData") for o in gc.get_objects()),
      "a TextArea creates no TerminalLayer or GridData wrapper")

theme.update(saved)
if errors:
    print(f"FAIL: {len(errors)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
