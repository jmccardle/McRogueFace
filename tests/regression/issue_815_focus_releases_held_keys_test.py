"""#815: on focus loss every key still held is RELEASED, to the owner its PRESSED found.

A window that loses focus never receives the releases of the keys held at that moment (they are
made where the window cannot see them). The engine used to forget those keys silently, so a
control that starts on PRESSED and commits on RELEASED waited forever. Now, on FocusLost:
  * each held key gets one RELEASED, routed as a real release is (scene.on_key, then the focus
    chain; a key the engine overlay owns goes to the overlay and never to the game);
  * those releases come before window.on_unfocus (as #590's capture releases do);
  * non-modifier keys first, with the modifiers as held then; then the modifier keys, each
    release clearing its own bit as a real one does;
  * the real release of such a key, arriving later (after refocus with the key still down), is
    dropped: no second RELEASED. A new PRESSED after refocus is a PRESSED, never a REPEATED;
  * a raising on_key follows #569: inside a frame the exception comes out of step() and the
    remaining releases (and on_unfocus) are not delivered; the held state is still forgotten.
"""
import os
import subprocess
import sys
import tempfile

import mcrfpy
from mcrfpy import automation

failures = []
K, S = mcrfpy.Key, mcrfpy.InputState


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


win = mcrfpy.window
scene = mcrfpy.Scene("t815")
mcrfpy.current_scene = scene
log = []
scene.on_key = lambda k, s: log.append((k, s))
win.on_unfocus = lambda: log.append("unfocus")
win.on_focus = lambda: log.append("focus")

# --- one held key: exactly one RELEASED, before on_unfocus --------------------------------
automation.keyDown("a")
automation.loseFocus()
check(log == [(K.A, S.PRESSED), (K.A, S.RELEASED), "unfocus"],
      f"held key released once on focus loss, before on_unfocus: {log}")
check(not mcrfpy.keyboard[K.A], "keyboard no longer reports the key held")
log.clear()
automation.keyUp("a")   # the real release, arriving while unfocused
check(log == [], f"the real release after focus loss is not a second RELEASED: {log}")
automation.gainFocus()
log.clear()

# --- refocus with the key still down: no REPEATED, no second release ----------------------
automation.keyDown("d")
automation.loseFocus()
automation.gainFocus()
log.clear()
automation.keyDown("d")          # X11's auto-repeat resumes: the engine sees a press
automation.keyUp("d")            # then the real release
check(log == [(K.D, S.PRESSED), (K.D, S.RELEASED)],
      f"after refocus a press is PRESSED and its release is delivered once: {log}")
log.clear()
# ...and when the key's stale release arrives after refocus without a new press:
automation.keyDown("e")
automation.loseFocus()
automation.gainFocus()
log.clear()
automation.keyUp("e")
check(log == [], f"a stale release after refocus is dropped: {log}")
automation.keyDown("e")
automation.keyUp("e")
check(log == [(K.E, S.PRESSED), (K.E, S.RELEASED)], f"the next keystroke of that key is whole: {log}")
log.clear()

# --- modifiers: non-modifier keys first with the modifiers held, then the modifiers -------
mods = []
scene.on_key = lambda k, s: mods.append((k, s, mcrfpy.keyboard.shift)) if s == S.RELEASED else None
automation.keyDown("shift")
automation.keyDown("b")
log.clear()
automation.loseFocus()
check(mods == [(K.B, S.RELEASED, True), (K.LEFT_SHIFT, S.RELEASED, False)],
      f"B released with shift held, then LShift released clearing it: {mods}")
check(mcrfpy.keyboard.shift is False, "no modifier reported after focus loss")
automation.gainFocus()
scene.on_key = lambda k, s: log.append((k, s))
log.clear()

# --- a key the focused drawable takes: its release routes as a real one -------------------
widget_log = []
w = mcrfpy.Frame(pos=(0, 0), size=(50, 50))
w.on_click = lambda *a: True
w.on_key = lambda k, s: widget_log.append((k, s)) or True
scene.children.append(w)
w.focus()
automation.keyDown("c")
automation.loseFocus()
check(log == [(K.C, S.PRESSED), (K.C, S.RELEASED), "unfocus"],
      f"scene.on_key sees the press and the synthesized release: {log}")
check(widget_log == [(K.C, S.PRESSED), (K.C, S.RELEASED)],
      f"the focused drawable gets the synthesized release too: {widget_log}")
automation.gainFocus()
w.unfocus()
log.clear()

# --- a release's callback presses another key: that key is released too, before on_unfocus --
def presses_b(k, st):
    log.append((k, st))
    if k == K.A and st == S.RELEASED:
        automation.keyDown("b")
scene.on_key = presses_b
automation.keyDown("a")
automation.loseFocus()
check(log == [(K.A, S.PRESSED), (K.A, S.RELEASED), (K.B, S.PRESSED), (K.B, S.RELEASED), "unfocus"],
      f"a key pressed during the releases gets its RELEASED as well: {log}")
check(not mcrfpy.keyboard[K.B], "the key pressed during the releases is not left held")
log.clear()
automation.gainFocus()
automation.keyUp("b")
check(log == ["focus"], f"its real release after refocus is not a second RELEASED: {log}")
scene.on_key = lambda k, s: log.append((k, s))
log.clear()

# --- inside a frame -------------------------------------------------------------------------
def tick(t, rt):
    automation.keyDown("f")
    automation.loseFocus()
mcrfpy.Timer("t815", tick, 10, once=True)
mcrfpy.step(0.1)
check(log == [(K.F, S.PRESSED), (K.F, S.RELEASED), "unfocus"], f"inside a frame: {log}")
automation.gainFocus()
log.clear()

# --- a key the developer tools own never reaches the game ---------------------------------
mcrfpy.set_dev_console(True)
automation.keyDown("`")              # opens the console, focused: the hotkey is the tools'
automation.keyUp("`")
automation.keyDown("g")              # the console owns the keyboard: G is the overlay's
log.clear()
automation.loseFocus()
check(log == ["unfocus"], f"a key the overlay owns is released to the overlay, not the game: {log}")
automation.gainFocus()
automation.keyDown("`")              # close it
automation.keyUp("`")
log.clear()
automation.keyDown("`")              # hold the hotkey (opens) across the focus loss
automation.loseFocus()
check(log == ["unfocus"], f"a held dev-tool hotkey's release is the tools': {log}")
automation.gainFocus()
automation.keyDown("`")
automation.keyUp("`")
mcrfpy.set_dev_console(False)
log.clear()

# --- #569: a raising on_key during the synthesized releases ---------------------------------
CHILD_IN_FRAME = r'''
import mcrfpy, sys
from mcrfpy import automation
s = mcrfpy.Scene("c815"); mcrfpy.current_scene = s
seen = []
def on_key(k, st):
    seen.append((str(k), str(st)))
    if st == mcrfpy.InputState.RELEASED: raise LookupError("release815")
s.on_key = on_key
mcrfpy.window.on_unfocus = lambda: seen.append("unfocus")
def cb(t, rt):
    automation.keyDown("a"); automation.keyDown("b")
    automation.loseFocus()
mcrfpy.Timer("t", cb, 10, once=True)
try:
    mcrfpy.step(0.1)
    print("STEP RETURNED", flush=True)
except LookupError as e:
    rel = [x for x in seen if x != "unfocus" and "RELEASED" in x[1]]
    print("CAUGHT %s releases=%d unfocus=%r focused=%r held=%r" % (
        e, len(rel), "unfocus" in seen, mcrfpy.window.focused,
        mcrfpy.keyboard[mcrfpy.Key.A] or mcrfpy.keyboard[mcrfpy.Key.B]), flush=True)
sys.exit(0)
'''

with tempfile.TemporaryDirectory() as d:
    path = os.path.join(d, "child.py")
    with open(path, "w") as f:
        f.write(CHILD_IN_FRAME)
    r = subprocess.run([sys.executable, "--headless", "--exec", path], capture_output=True,
                       text=True, timeout=120, stdin=subprocess.DEVNULL)
ok = (r.returncode == 0 and "CAUGHT release815 releases=1 unfocus=False focused=False held=False" in r.stdout
      and "STEP RETURNED" not in r.stdout)
check(ok, "a raising on_key stops the remaining releases and on_unfocus; the state is still forgotten")
if not ok:
    print("  rc=%d\n  stdout=%r\n  stderr=%r" % (r.returncode, r.stdout, r.stderr[-1500:]))

# --- a release's callback that presses a key every time: an error, not a hang -------------
CHILD_LOOP = r'''
import mcrfpy, sys
from mcrfpy import automation
s = mcrfpy.Scene("l815"); mcrfpy.current_scene = s
n = [0]
def on_key(k, st):
    if st == mcrfpy.InputState.RELEASED:
        n[0] += 1
        automation.keyDown("a" if k == mcrfpy.Key.B else "b")
s.on_key = on_key
def cb(t, rt):
    automation.keyDown("a")
    automation.loseFocus()
mcrfpy.Timer("t", cb, 10, once=True)
try:
    mcrfpy.step(0.1)
    print("STEP RETURNED", flush=True)
except RuntimeError as e:
    print("CAUGHT rounds=%d focused=%r held=%r msg=%s" % (
        n[0], mcrfpy.window.focused,
        mcrfpy.keyboard[mcrfpy.Key.A] or mcrfpy.keyboard[mcrfpy.Key.B], e), flush=True)
sys.exit(0)
'''
with tempfile.TemporaryDirectory() as d:
    path = os.path.join(d, "child_loop.py")
    with open(path, "w") as f:
        f.write(CHILD_LOOP)
    r = subprocess.run([sys.executable, "--headless", "--exec", path], capture_output=True,
                       text=True, timeout=120, stdin=subprocess.DEVNULL)
ok = (r.returncode == 0 and "CAUGHT rounds=16 focused=False held=False msg=focus loss:" in r.stdout
      and "STEP RETURNED" not in r.stdout)
check(ok, "a callback that presses a key on every release raises RuntimeError after 16 rounds; "
          "focus is lost and nothing is left held")
if not ok:
    print("  rc=%d\n  stdout=%r\n  stderr=%r" % (r.returncode, r.stdout, r.stderr[-1500:]))

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
