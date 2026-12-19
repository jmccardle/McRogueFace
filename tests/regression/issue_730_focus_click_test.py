"""Regression test for #730 (step 7): clicking focuses, only a drawable that handles clicks.

Plan section 5 and decision Q5 (John, 2026-12-18): a real-button PRESS sets the focus to the
deepest drawable on the Click hit path that handles keys or text, else to None; a drawable
with no on_click is never focused by clicking (it is not on a Click path, and an ancestor
without on_click does not take it either). The focus moves before the press is dispatched:
on_unfocus of the old, on_focus of the new, then the press's on_click. Wheel and motion never
move the focus. There is no Tab traversal.
"""
import sys
import mcrfpy
from mcrfpy import automation

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


log = []
scene = mcrfpy.Scene("t730_focus_click")
scene.activate()


def hooks(d, name, click=True, key=True, click_ret=True):
    if click:
        d.on_click = lambda pos, button, state: log.append(("click", name, state)) or click_ret
    if key:
        d.on_key = lambda key, state: log.append(("key", name)) or True
    d.on_focus = lambda: log.append(("focus", name))
    d.on_unfocus = lambda: log.append(("unfocus", name))


def reset():
    while len(scene.children):
        scene.children.pop()
    log.clear()


def click(x, y):
    automation.mouseDown((x, y))
    automation.mouseUp((x, y))


# --- a field with on_click and on_key takes focus; on_focus runs before the press ----------
reset()
a = mcrfpy.Frame(pos=(0, 0), size=(100, 100))
b = mcrfpy.Frame(pos=(200, 0), size=(100, 100))
hooks(a, "a")
hooks(b, "b")
scene.children.append(a)
scene.children.append(b)
automation.mouseDown((50, 50))
check(scene.focused is a and a.focused and not b.focused, "pressing a focuses a")
check(log == [("focus", "a"), ("click", "a", mcrfpy.InputState.PRESSED)],
      "on_focus runs before the press's on_click: %r" % log)
automation.mouseUp((50, 50))
check(scene.focused is a, "the release does not move the focus")
log.clear()
click(250, 50)
check(scene.focused is b, "pressing b focuses b")
check(log[:2] == [("unfocus", "a"), ("focus", "b")],
      "the old focus's on_unfocus runs before the new one's on_focus: %r" % log)

# --- a press on the focused drawable again changes nothing -----------------------------------
log.clear()
click(250, 50)
check(scene.focused is b and ("focus", "b") not in log and ("unfocus", "b") not in log,
      "pressing the focused drawable again fires no focus callbacks: %r" % log)

# --- on_key without on_click: never focused by clicking --------------------------------------
reset()
keys_only = mcrfpy.Frame(pos=(0, 0), size=(100, 100))
hooks(keys_only, "keys_only", click=False)
field = mcrfpy.Frame(pos=(200, 0), size=(100, 100))
hooks(field, "field")
scene.children.append(keys_only)
scene.children.append(field)
click(250, 50)
check(scene.focused is field, "the field took the focus")
click(50, 50)
check(scene.focused is None, "a press on a drawable with no on_click clears the focus")
check(("focus", "keys_only") not in log, "and never focuses it: %r" % log)

# --- on_click without on_key/on_text: clears the focus ---------------------------------------
reset()
button = mcrfpy.Frame(pos=(0, 0), size=(100, 100))
hooks(button, "button", key=False)
field = mcrfpy.Frame(pos=(200, 0), size=(100, 100))
hooks(field, "field")
scene.children.append(button)
scene.children.append(field)
click(250, 50)
check(scene.focused is field, "the field took the focus")
click(50, 50)
check(scene.focused is None, "a press on a button that takes no keys clears the focus")
check(log[-3:] == [("unfocus", "field"), ("click", "button", mcrfpy.InputState.PRESSED),
                   ("click", "button", mcrfpy.InputState.RELEASED)],
      "on_unfocus runs before the button's press: %r" % log[-3:])

# --- a press on nothing clears the focus -----------------------------------------------------
click(250, 50)
check(scene.focused is field, "the field took the focus again")
click(500, 500)
check(scene.focused is None, "a press on empty space clears the focus")

# --- on_text counts as taking keys -----------------------------------------------------------
reset()
t = mcrfpy.Frame(pos=(0, 0), size=(100, 100))
t.on_click = lambda pos, button, state: True
t.on_text = lambda text: True
scene.children.append(t)
click(50, 50)
check(scene.focused is t, "a drawable with on_click and on_text is focused by clicking")

# --- along a bubbled path: the deepest drawable that has on_click and takes keys -------------
reset()
outer = mcrfpy.Frame(pos=(0, 0), size=(300, 300))
mid = mcrfpy.Frame(pos=(10, 10), size=(200, 200))
inner = mcrfpy.Frame(pos=(10, 10), size=(50, 50))
hooks(outer, "outer", click_ret=None)
hooks(mid, "mid", click_ret=None)
hooks(inner, "inner", key=False, click_ret=None)   # a button inside a focusable box
outer.children.append(mid)
mid.children.append(inner)
scene.children.append(outer)
click(30, 30)
check(scene.focused is mid, "the deepest focusable drawable on the click path takes it: %r"
      % (scene.focused,))

# An ancestor that takes keys but has no on_click does not take the focus.
reset()
box = mcrfpy.Frame(pos=(0, 0), size=(300, 300))
hooks(box, "box", click=False)
btn = mcrfpy.Frame(pos=(10, 10), size=(50, 50))
hooks(btn, "btn", key=False)
box.children.append(btn)
scene.children.append(box)
box.focus()
click(30, 30)
check(scene.focused is None, "an ancestor without on_click is not focused by a click inside it")

# --- other buttons press too; wheel and motion never move the focus --------------------------
reset()
f = mcrfpy.Frame(pos=(0, 0), size=(100, 100))
hooks(f, "f")
f.on_scroll = lambda pos, delta: True
scene.children.append(f)
automation.mouseDown((50, 50), button="right")
automation.mouseUp((50, 50), button="right")
check(scene.focused is f, "a right-button press focuses too")
f.unfocus()
automation.moveTo((60, 60))
automation.scroll(1, (60, 60))
check(scene.focused is None, "motion and the wheel do not focus")
f.focus()
automation.moveTo((500, 500))
automation.scroll(1, (500, 500))
check(scene.focused is f, "motion and the wheel elsewhere do not clear the focus")

# --- a Python subclass with on_click and on_key methods is focusable -------------------------
class Field(mcrfpy.Frame):
    def on_click(self, pos, button, state):
        return True

    def on_key(self, key, state):
        return True


reset()
sub = Field(pos=(0, 0), size=(100, 100))
scene.children.append(sub)
click(50, 50)
check(scene.focused is sub, "a subclass with on_click and on_key methods is focused by clicking")

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
