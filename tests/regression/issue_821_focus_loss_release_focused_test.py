"""#821: a RELEASED caused by focus loss is delivered with window.focused == False.

Since #815 a key held when the window loses focus gets its RELEASED. A hold-to-act control
(start on PRESSED, act on RELEASED, cancel on focus loss) must tell that release from a real one
in on_key itself, so every release the focus loss causes sees mcrfpy.window.focused False:
  * the held keys' releases (scene.on_key and the focused drawable's on_key);
  * a key pressed by a release's callback, released in a later round (#815);
  * the mouse capture's releases (#590: on_click RELEASED of the holder);
then on_unfocus, as before. A real release while focused sees True. A focus loss with nothing
held behaves as before (on_unfocus once), and focus regained reads True again.

This is the automation path (automation.loseFocus()); the SDL paths (X11 FocusOut, a web window
or canvas blur), whose key-ups arrive before the focus event, are
tests/integration/focus_loss_release_x11_test.py and tests/wasm/run_wasm_key_tests.py.
"""
import sys

import mcrfpy
from mcrfpy import automation

failures = []
K, S = mcrfpy.Key, mcrfpy.InputState
win = mcrfpy.window


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


scene = mcrfpy.Scene("t821")
mcrfpy.current_scene = scene
log = []
scene.on_key = lambda k, s: log.append(("scene", k, s, win.focused))
win.on_unfocus = lambda: log.append(("unfocus", win.focused))
win.on_focus = lambda: log.append(("focus", win.focused))

# --- a real keystroke while focused: True on both edges --------------------------------------
automation.keyDown("a")
automation.keyUp("a")
check(log == [("scene", K.A, S.PRESSED, True), ("scene", K.A, S.RELEASED, True)],
      f"a real release while focused sees focused True: {log}")
log.clear()

# --- a held key, then focus loss: the release sees False, then on_unfocus ---------------------
automation.keyDown("a")
automation.loseFocus()
check(log == [("scene", K.A, S.PRESSED, True), ("scene", K.A, S.RELEASED, False), ("unfocus", False)],
      f"the focus-loss release sees focused False, then on_unfocus: {log}")
log.clear()
automation.gainFocus()
check(log == [("focus", True)] and win.focused, f"focus regained reads True: {log}")
log.clear()

# --- the focused drawable's on_key sees it too ------------------------------------------------
widget = []
w = mcrfpy.Frame(pos=(0, 0), size=(50, 50))
w.on_click = lambda *a: True
w.on_key = lambda k, s: widget.append((k, s, win.focused)) or True
scene.children.append(w)
w.focus()
automation.keyDown("c")
automation.loseFocus()
check(widget == [(K.C, S.PRESSED, True), (K.C, S.RELEASED, False)],
      f"the focused drawable's release sees focused False: {widget}")
automation.gainFocus()
w.unfocus()
log.clear()

# --- the idiom: cancel on a focus-loss release, act on a real one ----------------------------
acted = []
def hold_to_act(k, s):
    if k != K.SPACE:
        return
    if s == S.RELEASED:
        acted.append("act" if win.focused else "cancel")
scene.on_key = hold_to_act
automation.keyDown("space"); automation.keyUp("space")
automation.keyDown("space"); automation.loseFocus()
check(acted == ["act", "cancel"], f"a hold-to-act control tells the two releases apart: {acted}")
automation.gainFocus()
scene.on_key = lambda k, s: log.append(("scene", k, s, win.focused))
log.clear()

# --- released in rounds (#815): the key a release's callback pressed sees False too ----------
def presses_b(k, st):
    log.append(("scene", k, st, win.focused))
    if k == K.A and st == S.RELEASED:
        automation.keyDown("b")
scene.on_key = presses_b
automation.keyDown("a")
automation.loseFocus()
check(log == [("scene", K.A, S.PRESSED, True), ("scene", K.A, S.RELEASED, False),
              ("scene", K.B, S.PRESSED, False), ("scene", K.B, S.RELEASED, False), ("unfocus", False)],
      f"every round's releases see focused False: {log}")
automation.gainFocus()
automation.keyUp("b")
scene.on_key = lambda k, s: log.append(("scene", k, s, win.focused))
log.clear()

# --- inside a frame ---------------------------------------------------------------------------
def tick(t, rt):
    automation.keyDown("f")
    automation.loseFocus()
mcrfpy.Timer("t821", tick, 10, once=True)
mcrfpy.step(0.1)
check(log == [("scene", K.F, S.PRESSED, True), ("scene", K.F, S.RELEASED, False), ("unfocus", False)],
      f"inside a frame: {log}")
automation.gainFocus()
log.clear()

# --- nothing held: as before ------------------------------------------------------------------
automation.loseFocus()
check(log == [("unfocus", False)] and not win.focused, f"a focus loss with nothing held: {log}")
automation.loseFocus()
check(log == [("unfocus", False)], f"a repeated focus loss calls nothing: {log}")
automation.gainFocus()
check(log == [("unfocus", False), ("focus", True)] and win.focused, f"then focus: {log}")
log.clear()

# --- the mouse capture's release (#590) sees False too ----------------------------------------
clicks = []
pad = mcrfpy.Frame(pos=(100, 100), size=(100, 100))
pad.on_click = lambda pos, b, a: clicks.append((b, a, win.focused)) or True
scene.children.append(pad)
automation.mouseDown((150, 150))
automation.loseFocus()
check(clicks == [(mcrfpy.MouseButton.LEFT, S.PRESSED, True), (mcrfpy.MouseButton.LEFT, S.RELEASED, False)],
      f"the capture's focus-loss release sees focused False: {clicks}")
check(log == [("unfocus", False)], f"then on_unfocus: {log}")
automation.gainFocus()
clicks.clear()
automation.mouseDown((150, 150))
automation.mouseUp((150, 150))
check(clicks == [(mcrfpy.MouseButton.LEFT, S.PRESSED, True), (mcrfpy.MouseButton.LEFT, S.RELEASED, True)],
      f"a real button release while focused sees True: {clicks}")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
