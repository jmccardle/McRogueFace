"""#730 (plan-730 §1.3, §3.3): mcrfpy.TextInput, one line of editable text.

The document is C++ (mcrf::text::Editor) painted onto a private terminal. Driven with automation
(click, dragTo, typewrite, hotkey, keyDown/keyUp); colours read from screenshots at known cells.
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
TMP = tempfile.mkdtemp(prefix="mcrf730_ti_")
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
theme.input_bg_focused = (0, 0, 200, 255)
theme.text = (255, 255, 255)
theme.text_muted = (90, 90, 90)
theme.caret = (255, 0, 0)
theme.caret_blink = 0.0
theme.selection_bg = (0, 200, 0)
PAD = int(theme.padding)

sc = mcrfpy.Scene("t730_textinput")
mcrfpy.current_scene = sc
outer = mcrfpy.Frame(pos=(0, 0), size=(800, 400))
outer_keys = []
outer.on_key = lambda k, s: outer_keys.append((k, s)) or False
sc.children.append(outer)
POS = (20, 20)
changes = []
ti = mcrfpy.TextInput(pos=POS, placeholder=FULL * 3, history=3, on_change=lambda: changes.append(ti.text))
outer.children.append(ti)
CW, CH = int(ti.cell_size.x), int(ti.cell_size.y)
COLS = (240 - 2 * PAD) // CW

_n = [0]


def shot():
    _n[0] += 1
    path = os.path.join(TMP, f"s{_n[0]}.png")
    automation.screenshot(path)
    return _png.read_png(path)


def px(img, x, y):
    w, h, ch, data = img
    i = (y * w + x) * ch
    return tuple(data[i:i + 3])


def cell_px(img, cx, dx=None):
    x = POS[0] + PAD + cx * CW + (CW // 2 if dx is None else dx)
    y = POS[1] + PAD + CH // 2
    return px(img, x, y)


def cell_pos(cx, frac=0.5):
    return (POS[0] + PAD + cx * CW + int(CW * frac), POS[1] + PAD + CH // 2)


# ---- the type --------------------------------------------------------------------------------
check(isinstance(ti, mcrfpy.Drawable) and type(ti) is mcrfpy.TextInput, "TextInput is a Drawable")
check(outer.children[0] is ti, "identity through children")
check(ti.h == CH + 2 * PAD and ti.w == 240, f"default size: 240 x one row + padding: {ti.w}x{ti.h}")
check(ti.text == "" and ti.cursor == 0 and ti.selection is None, "starts empty")
check(ti.history == 3 and ti.history_items == [], "history")
check(not hasattr(mcrfpy.TextInput, "write") and not hasattr(mcrfpy.TextInput, "log"), "no log members")
try:
    ti.text = "a\nb"
    check(False, "a newline in text raises ValueError")
except ValueError:
    check(True, "a newline in text raises ValueError")
try:
    ti.insert("\x07")
    check(False, "a control character raises ValueError")
except ValueError:
    check(True, "a control character raises ValueError")

img = shot()
check(cell_px(img, 1) == (90, 90, 90), f"the placeholder is drawn in text_muted: {cell_px(img, 1)}")
check(cell_px(img, 5) == (0, 0, 255), f"the background is input_bg: {cell_px(img, 5)}")

# ---- typing ----------------------------------------------------------------------------------
automation.click(cell_pos(0))
check(sc.focused is ti, "a click focuses it")
img = shot()
check(cell_px(img, 5) == (0, 0, 200), "focused: input_bg_focused")
check(cell_px(img, 0, dx=0) == (255, 0, 0), f"the caret is a bar in theme.caret: {cell_px(img, 0, dx=0)}")
automation.typewrite("hello world")
check(ti.text == "hello world" and ti.cursor == 11, f"typed: {ti.text!r} at {ti.cursor}")
check(changes[-1] == "hello world" and len(changes) == 11, f"on_change after every edit: {len(changes)}")
check(all(k[0] not in (mcrfpy.Key.H, mcrfpy.Key.SPACE) for k in outer_keys if k[1] == mcrfpy.InputState.PRESSED),
      "typed keys' presses do not reach ancestors")
key("left")
key("left")
key("backspace")
check(ti.text == "hello wold" and ti.cursor == 8, f"Left, Left, Backspace: {ti.text!r} {ti.cursor}")
key("left", ctrl=True)
check(ti.cursor == 6, f"Ctrl+Left moves by word: {ti.cursor}")
key("backspace", ctrl=True)
check(ti.text == "wold", f"Ctrl+Backspace deletes a word: {ti.text!r}")
key("end")
check(ti.cursor == 4, "End")
key("home", shift=True)
check(ti.selection == (0, 4) and ti.selected_text == "wold", f"Shift+Home selects: {ti.selection}")
ti.insert("w  d")
key("home", shift=True)
img = shot()
check(cell_px(img, 1) == (0, 200, 0), f"selected cells on selection_bg: {cell_px(img, 1)}")
automation.typewrite("X")
check(ti.text == "X" and ti.selection is None, f"typing replaces the selection: {ti.text!r}")

# ---- clipboard -------------------------------------------------------------------------------
ti.text = "copy me"
automation.hotkey("ctrl", "a")
check(ti.selected_text == "copy me", "Ctrl+A")
mcrfpy.clipboard.set("")
automation.hotkey("ctrl", "c")
check(mcrfpy.clipboard.get() == "copy me", f"Ctrl+C: {mcrfpy.clipboard.get()!r}")
automation.hotkey("ctrl", "x")
check(ti.text == "" and mcrfpy.clipboard.get() == "copy me", "Ctrl+X")
mcrfpy.clipboard.set("pasted\nline")
automation.hotkey("ctrl", "v")
check(ti.text == "pasted line", f"Ctrl+V; a newline becomes a space: {ti.text!r}")

# ---- undo ------------------------------------------------------------------------------------
ti.text = ""
automation.typewrite("abc def")
automation.hotkey("ctrl", "z")
check(ti.text == "abc ", f"undo takes back the last word: {ti.text!r}")
automation.hotkey("ctrl", "z")
check(ti.text == "", f"then the first: {ti.text!r}")
automation.hotkey("ctrl", "y")
check(ti.text == "abc ", f"Ctrl+Y redoes: {ti.text!r}")
automation.hotkey("ctrl", "shift", "z")
check(ti.text == "abc def", f"Ctrl+Shift+Z redoes: {ti.text!r}")
check(ti.undo() is True and ti.text == "abc ", "undo()")
check(ti.redo() is True and ti.text == "abc def", "redo()")

# ---- submit and history ----------------------------------------------------------------------
submitted = []
ti.on_submit = lambda t: submitted.append(t) or t != "keep"
key("enter")
check(submitted == ["abc def"] and ti.text == "" and ti.history_items == ["abc def"],
      f"Enter submits; truthy clears and records: {submitted} {ti.text!r} {ti.history_items}")
automation.typewrite("keep")
key("enter")
check(ti.text == "keep" and ti.history_items == ["abc def"], "falsy keeps the text, records nothing")
ti.text = ""
for word in ("one", "two", "three", "four"):
    automation.typewrite(word)
    key("enter")
check(ti.history_items == ["two", "three", "four"], f"history keeps the newest 3: {ti.history_items}")
automation.typewrite("draft")
key("up")
check(ti.text == "four" and ti.cursor == 4, f"Up recalls the newest: {ti.text!r}")
key("up")
key("up")
key("up")
check(ti.text == "two", f"and stops at the oldest: {ti.text!r}")
key("down")
key("down")
key("down")
check(ti.text == "draft", f"Down past the newest restores the draft: {ti.text!r}")
ti.history_items = ["a", "b"]
check(ti.history_items == ["a", "b"], "history_items is writable")

# ---- Escape and Tab pass; on_key runs first --------------------------------------------------
outer_keys.clear()
key("escape")
key("tab")
seen = [k for k, s in outer_keys if s == mcrfpy.InputState.PRESSED]
check(mcrfpy.Key.ESCAPE in seen and mcrfpy.Key.TAB in seen, f"Escape and Tab reach the ancestors: {seen}")
ti.text = ""
ti.on_key = lambda k, s: True
automation.typewrite("zz")
check(ti.text == "zz", f"on_key consuming the key still lets its text type (text is its own event): {ti.text!r}")
ti.on_key = None
ti.on_text = lambda t: True
automation.typewrite("q")
check(ti.text == "zz", "on_text consuming the text means no edit")
ti.on_text = None

# ---- horizontal scroll -----------------------------------------------------------------------
ti.text = "a" * (COLS * 2) + FULL
img = shot()
caret_cols = [c for c in range(COLS) if cell_px(img, c, dx=0) == (255, 0, 0)]
check(len(caret_cols) == 1 and caret_cols[0] > COLS // 2, f"a long line scrolls: the caret at its end is in view: {caret_cols}")
key("home")
img = shot()
check(cell_px(img, 0, dx=0) == (255, 0, 0), "Home scrolls back to the start")

# ---- mouse -----------------------------------------------------------------------------------
ti.text = "drag to select"
automation.click(cell_pos(2, 0.2))
check(ti.cursor == 2, f"a click places the caret at the nearest boundary: {ti.cursor}")
automation.moveTo(cell_pos(0, 0.1))
automation.dragTo(cell_pos(3, 0.9))
check(ti.selected_text == "drag", f"a drag selects: {ti.selected_text!r}")
automation.keyDown("shift")
automation.click(cell_pos(6, 0.9))
automation.keyUp("shift")
check(ti.selected_text == "drag to", f"Shift+click extends: {ti.selected_text!r}")

# ---- read-only -------------------------------------------------------------------------------
ti.editable = False
ti.text = "locked"
automation.click(cell_pos(2))
automation.typewrite("x")
key("backspace")
check(ti.text == "locked", "not editable: typing does nothing")
img = shot()
check(cell_px(img, 2, dx=0) != (255, 0, 0), "and there is no caret")
ti.select(0, 3)
check(ti.copy() is True and mcrfpy.clipboard.get() == "loc", "selecting and copying still work")
check(ti.cut() is False and ti.paste() is False, "cut() and paste() refuse")
ti.editable = True

# ---- focus out hides the caret ---------------------------------------------------------------
ti.unfocus()
img = shot()
check(cell_px(img, ti.cursor, dx=0) != (255, 0, 0), "unfocused: no caret")

theme.update(saved)
# ---- a size the widget's terminal cannot have raises, and changes nothing (#730 review) ---------
for _mk in (lambda: mcrfpy.TextArea(pos=(0, 0), size=(200, 100)),
            lambda: mcrfpy.TextInput(pos=(0, 0), size=(200, 30)),
            lambda: mcrfpy.TreeView(pos=(0, 0), size=(200, 100), root=mcrfpy.TreeNode("r"))):
    _w = _mk()
    _name = type(_w).__name__
    for _how, _do in (("w =", lambda: setattr(_w, "w", 1e7)),
                      ("size =", lambda: setattr(_w, "size", (1e7, 100))),
                      ("resize()", lambda: _w.resize(1e7, 100)),
                      ("animate(w)", lambda: _w.animate("w", 1e7, 1.0))):
        try:
            _do()
            check(False, f"{_name}.{_how} with more than 65535 columns raises ValueError")
        except ValueError:
            check(tuple(_w.size)[0] == 200, f"{_name}.{_how}: ValueError, size unchanged")
    _w.w = 300
    check(_w.w == 300, f"{_name}: an ordinary size still works")
_ti = mcrfpy.TextInput(pos=(0, 0), size=(200, 30))
_ti.h = 1e7
check(_ti.h == 1e7, "a TextInput is one row: any height is accepted")

if errors:
    print(f"FAIL: {len(errors)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
