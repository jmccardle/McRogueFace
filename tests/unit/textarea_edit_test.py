"""#730 (plan-730 §1.3, §3.3): TextArea(log=False), the editor.

The document is C++ (mcrf::text::Editor) laid out in visual rows (soft wrap at spaces, or a
horizontal scroll) and painted onto a private terminal. Driven with automation; colours read from
screenshots at known cells.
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
TMP = tempfile.mkdtemp(prefix="mcrf730_tae_")
atexit.register(shutil.rmtree, TMP, True)


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


def key(name, shift=False, ctrl=False):
    if ctrl:
        automation.keyDown("ctrl")
    if shift:
        automation.keyDown("shift")
    automation.keyDown(name)
    automation.keyUp(name)
    if shift:
        automation.keyUp("shift")
    if ctrl:
        automation.keyUp("ctrl")


FULL = "\u2588"
theme = mcrfpy.theme
saved = theme.copy()
theme.input_bg = (0, 0, 255, 255)
theme.input_bg_focused = (0, 0, 255, 255)
theme.text = (255, 255, 255)
theme.caret = (255, 0, 0)
theme.caret_blink = 0.0
theme.selection_bg = (0, 200, 0)
PAD = int(theme.padding)

sc = mcrfpy.Scene("t730_textarea_edit")
mcrfpy.current_scene = sc
POS = (20, 20)
ta = mcrfpy.TextArea(pos=POS, size=(400, 200), text="first line\n    indented\nlast")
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


def cell_px(img, cx, cy, dx=None):
    w, h, ch, data = img
    x = POS[0] + PAD + cx * CW + (CW // 2 if dx is None else dx)
    y = POS[1] + PAD + cy * CH + CH // 2
    i = (y * w + x) * ch
    return tuple(data[i:i + 3])


def cell_pos(cx, cy, frac=0.5):
    return (POS[0] + PAD + cx * CW + int(CW * frac), POS[1] + PAD + cy * CH + CH // 2)


# ---- the type and the modes ------------------------------------------------------------------
check(ta.log is False and ta.editable and ta.wrap, "document mode by default")
check(ta.line_count == 3 and ta.text == "first line\n    indented\nlast", "text and line_count")
check(ta.cursor == (0, 0) and ta.selection is None, f"the caret starts at the beginning: {ta.cursor}")
check("lines=3" in repr(ta), repr(ta))
for name in ("scrollback", "follow_tail"):
    try:
        getattr(ta, name)
        check(False, f"{name} raises AttributeError in document mode")
    except AttributeError:
        check(True, f"{name} raises AttributeError in document mode")
try:
    ta.write("x")
    check(False, "write() raises AttributeError in document mode")
except AttributeError:
    check(True, "write() raises AttributeError in document mode")
log = mcrfpy.TextArea(log=True, size=(100, 50))
for name in ("editable", "wrap", "cursor", "selection", "line_count", "on_submit", "on_change"):
    try:
        getattr(log, name)
        check(False, f"{name} raises AttributeError in log mode")
    except AttributeError:
        check(True, f"{name} raises AttributeError in log mode")
for call in (lambda: log.insert("x"), lambda: log.undo(), lambda: log.select((0, 0), (0, 1))):
    try:
        call()
        check(False, "a document method raises AttributeError in log mode")
    except AttributeError:
        check(True, "a document method raises AttributeError in log mode")
for kw in ({"log": True, "editable": False}, {"log": True, "on_submit": print}, {"scrollback": 5},
           {"follow_tail": False}):
    try:
        mcrfpy.TextArea(**kw)
        check(False, f"{kw} raises TypeError")
    except TypeError:
        check(True, f"{kw} raises TypeError")

# ---- drawing ---------------------------------------------------------------------------------
ta.text = FULL + "\n" + " " + FULL
img = shot()
check(cell_px(img, 0, 0) == (255, 255, 255) and cell_px(img, 1, 1) == (255, 255, 255), "text in theme.text")
check(cell_px(img, 0, 1) == (0, 0, 255), "blank cells show input_bg")
check(cell_px(img, 1, 0, dx=0) != (255, 0, 0), "no caret before focus")

# ---- mouse: caret, drag, Shift+click ---------------------------------------------------------
ta.text = "first line\n    indented\nlast"
automation.click(cell_pos(3, 1, 0.2))
check(sc.focused is ta and ta.cursor == (1, 3), f"a click focuses and places the caret: {ta.cursor}")
img = shot()
check(cell_px(img, 3, 1, dx=0) == (255, 0, 0), f"the caret is drawn there in theme.caret: {cell_px(img, 3, 1, dx=0)}")
automation.click(cell_pos(30, 0))
check(ta.cursor == (0, 10), f"a click past a line's end goes to its end: {ta.cursor}")
automation.click(cell_pos(5, ROWS - 1))
check(ta.cursor == (2, 4), f"a click below the text goes to the last line: {ta.cursor}")
automation.moveTo(cell_pos(0, 0, 0.1))
automation.dragTo(cell_pos(4, 0, 0.9))
check(ta.selected_text == "first" and ta.selection == ((0, 0), (0, 5)), f"a drag selects: {ta.selection}")
automation.keyDown("shift")
automation.click(cell_pos(7, 1, 0.1))
automation.keyUp("shift")
check(ta.selected_text == "first line\n    ind", f"Shift+click extends across lines: {ta.selected_text!r}")
img = shot()
check(cell_px(img, 10, 0) == (0, 200, 0), f"a selected line end shows one selected cell: {cell_px(img, 10, 0)}")
check(cell_px(img, 1, 1) == (0, 200, 0), "selected blanks on selection_bg")
check(cell_px(img, 12, 1) == (0, 0, 255), "unselected cells are not")

# ---- keys ------------------------------------------------------------------------------------
ta.cursor = (1, 8)
key("home")
check(ta.cursor == (1, 4), f"Home goes to the indentation first: {ta.cursor}")
key("home")
check(ta.cursor == (1, 0), "then to column 0")
key("end")
check(ta.cursor == (1, 12), "End")
key("down")
check(ta.cursor == (2, 4), f"Down keeps the column where it can: {ta.cursor}")
key("up")
check(ta.cursor == (1, 12), f"and Up returns to the preferred column: {ta.cursor}")
key("end", ctrl=True)
check(ta.cursor == (2, 4), "Ctrl+End")
key("home", ctrl=True, shift=True)
check(ta.selection == ((0, 0), (2, 4)), "Ctrl+Shift+Home selects to the start")
key("right")
check(ta.cursor == (2, 4) and ta.selection is None, "Right collapses a selection to its end")

# Enter keeps the indentation; Tab and Shift+Tab
ta.cursor = (1, 12)
key("enter")
check(ta.text == "first line\n    indented\n    \nlast" and ta.cursor == (2, 4), f"Enter indents: {ta.text!r}")
automation.typewrite("x")
key("tab")
check(ta.text.splitlines()[2] == "    x   " and ta.cursor == (2, 8), f"Tab to the next multiple of 4: {ta.text!r}")
key("tab", shift=True)
check(ta.text.splitlines()[2] == "x   ", f"Shift+Tab dedents the line: {ta.text!r}")
ta.select((0, 2), (1, 3))
key("tab")
check(ta.text.splitlines()[:2] == ["    first line", "        indented"], f"Tab indents a block: {ta.text!r}")
check(ta.selection == ((0, 6), (1, 7)), f"the selection follows: {ta.selection}")
key("tab", shift=True)
check(ta.text.splitlines()[:2] == ["first line", "    indented"], "Shift+Tab dedents it")
key("escape")
check(ta.selection == ((0, 2), (1, 3)), "Escape does nothing to the selection (never the widget's)")

# Backspace at a line start joins lines; Delete at the end too
ta.text = "ab\ncd"
ta.cursor = (1, 0)
key("backspace")
check(ta.text == "abcd" and ta.cursor == (0, 2), f"Backspace joins lines: {ta.text!r}")
key("enter")
key("left")
key("delete")
check(ta.text == "abcd", f"Delete at a line end joins: {ta.text!r}")

# undo / redo
ta.text = ""
automation.typewrite("one two")
key("enter")
automation.typewrite("three")
automation.hotkey("ctrl", "z")
check(ta.text == "one two\n", f"undo: {ta.text!r}")
automation.hotkey("ctrl", "z")
check(ta.text == "one two", f"undo the Enter: {ta.text!r}")
automation.hotkey("ctrl", "z")
automation.hotkey("ctrl", "z")
check(ta.text == "", f"undo everything: {ta.text!r}")
check(ta.undo() is False, "nothing left to undo")
automation.hotkey("ctrl", "shift", "z")
check(ta.text == "one ", f"redo: {ta.text!r}")

# ---- wrap ------------------------------------------------------------------------------------
words = " ".join(["word"] * 40)
ta.text = words
ta.cursor = (0, 0)
key("down")
row2 = ta.cursor
check(row2[0] == 0 and 0 < row2[1] <= COLS and words[row2[1] - 1] == " ",
      f"Down moves to the next visual row of a wrapped line, which starts after a space: {row2}")
ta.wrap = False
ta.cursor = (0, 0)
key("down")
check(ta.cursor == (0, len(words)), f"without wrap, Down on the only line goes to its end: {ta.cursor}")
img = shot()
caret = [c for c in range(COLS) if cell_px(img, c, 0, dx=0) == (255, 0, 0)]
check(len(caret) == 1, f"and the view scrolls horizontally to show the caret: {caret}")
ta.wrap = True

# ---- scrolling -------------------------------------------------------------------------------
ta.text = "\n".join(f"line {i}" for i in range(100))
check(ta.line_count == 100, "100 lines")
ta.cursor = (0, 0)
check(ta.scroll == 0, "at the top")
key("pagedown")
check(ta.cursor[0] == ROWS - 1 and ta.scroll == 0, f"PageDown moves a page: {ta.cursor} scroll {ta.scroll}")
key("pagedown")
check(ta.scroll > 0 and ta.cursor[0] - ta.scroll < ROWS, f"the view follows the caret: {ta.scroll}")
ta.scroll = 0
automation.scroll(-2, cell_pos(3, 3))
check(ta.scroll == 6, f"the wheel scrolls 3 rows a notch: {ta.scroll}")
outer_scroll = []
holder = mcrfpy.Frame(pos=(0, 0), size=(800, 600))
holder.on_scroll = lambda p, d: outer_scroll.append(d.y) or True
sc.children.insert(0, holder)
sc.children.remove(ta)
holder.children.append(ta)
automation.scroll(5, cell_pos(3, 3))
automation.scroll(1, cell_pos(3, 3))
check(ta.scroll == 0 and outer_scroll == [1.0], f"at the top the wheel passes: {outer_scroll}")
ta.scroll_to(50)
check(ta.scroll == 50, f"scroll_to: {ta.scroll}")
ta.scroll = 1000
check(ta.scroll == 100 - ROWS, f"scroll clamps: {ta.scroll}")

# ---- submit, on_change -----------------------------------------------------------------------
got = []
changes = []
ta.text = "print(1)"
ta.on_submit = lambda t: got.append(t) or True
ta.on_change = lambda: changes.append(1)
ta.cursor = (0, 8)
key("enter", ctrl=True)
check(got == ["print(1)"] and ta.text == "print(1)", f"Ctrl+Enter submits; the text stays: {got}")
check(changes == [], "submitting is not a change")
automation.typewrite("x")
check(changes == [1], "a typed character is a change")


def normalise():
    changes.append(2)
    ta.text = ta.text.upper()


ta.on_change = normalise
automation.typewrite("y")
check(ta.text == "PRINT(1)XY" and changes == [1, 2], f"a change made by on_change does not call it again: {changes}")
ta.on_change = None
ta.on_submit = None
key("enter", ctrl=True)
check(ta.text == "PRINT(1)XY", "Ctrl+Enter without on_submit does not edit")

# ---- read-only -------------------------------------------------------------------------------
ta.editable = False
ta.text = "locked"
automation.click(cell_pos(2, 0))
automation.typewrite("abc")
key("enter")
key("tab")
check(ta.text == "locked", "not editable: no edits")
automation.hotkey("ctrl", "a")
mcrfpy.clipboard.set("")
automation.hotkey("ctrl", "c")
check(mcrfpy.clipboard.get() == "locked", "select and copy still work")
ta.editable = True

# ---- control characters ----------------------------------------------------------------------
try:
    ta.text = "a\x1bb"
    check(False, "ESC in text raises ValueError")
except ValueError:
    check(True, "ESC in text raises ValueError")
ta.text = "tab\there\r\nwindows"
check(ta.text == "tab\there\nwindows", f"\\r\\n becomes \\n, tabs stay: {ta.text!r}")

# ---- a cycle through on_change / on_submit is collected (#441) --------------------------------
import gc  # noqa: E402
import weakref  # noqa: E402
def collected(build):
    """build() makes a cycle that runs through C++ (a callback closing over its own widget,
    built in a function so the closure holds a cell, not a global) and returns a weakref to
    a member. Only the cycle collector can free it."""
    r = build()
    gc.collect()
    return r() is None


def text_cycle(cls, attr):
    def build():
        t = cls()
        setattr(t, attr, lambda *a: t)
        return weakref.ref(t)
    return build


for cls in (mcrfpy.TextArea, mcrfpy.TextInput):
    for attr in ("on_change", "on_submit"):
        check(collected(text_cycle(cls, attr)), f"a {cls.__name__} in a cycle through {attr} is collected")

theme.update(saved)
if errors:
    print(f"FAIL: {len(errors)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
