"""#730 (D3): a press outside the developer tools clears the overlay's focus, a press a scene
drawable's mouse capture takes included.

Hold left on a scene drawable that consumes the press (it captures the mouse, #590), focus the
console with its hotkey, then press right on the scene: the press is still the capture holder's,
as before, and the console lets the keyboard go (keys reach scene.on_key again).

Headless with the tools enabled.
"""
import sys

import mcrfpy
from mcrfpy import automation

errors = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


keys, presses = [], []
scene = mcrfpy.Scene("t730_capture_defocus")
scene.on_key = lambda k, s: keys.append((k.name, s.name))
mcrfpy.current_scene = scene
holder = mcrfpy.Frame(pos=(300, 500), size=(200, 200), fill_color=(0, 60, 0, 255))
holder.on_click = lambda pos, b, a: presses.append((b.name, a.name)) or True
scene.children.append(holder)
mcrfpy.set_dev_console(True)
r = {}


def tap(name):
    automation.keyDown(name)
    automation.keyUp(name)


def go(timer, runtime):
    timer.stop()
    automation.mouseDown((400, 600))                       # consumed: the holder captures
    r["captured"] = mcrfpy.mouse.capture is holder
    tap("`")                                               # opens the console, focused
    del keys[:]
    tap("f5")
    r["focused_keys"] = list(keys)                         # the console's
    automation.mouseDown((400, 600), button="right")       # taken by the capture
    r["presses"] = list(presses)
    tap("f5")
    r["after_press"] = list(keys)
    automation.mouseUp((400, 600), button="right")
    automation.mouseUp((400, 600))
    r["released"] = mcrfpy.mouse.capture is None
    tap("`")                                               # focus
    tap("`")                                               # close
    r["done"] = True


mcrfpy.Timer("go", go, 10)
for _ in range(10):
    mcrfpy.step(0.02)
    if r.get("done"):
        break

check(r.get("done"), "the scenario ran")
check(r["captured"], "the consumed press captured the mouse")
check(r["focused_keys"] == [], f"the focused console takes the keys: {r['focused_keys']}")
check(r["presses"] == [("LEFT", "PRESSED"), ("RIGHT", "PRESSED")],
      f"the right press still goes to the capture holder: {r['presses']}")
check(r["after_press"] == [("F5", "PRESSED"), ("F5", "RELEASED")],
      f"a press the capture took clears the overlay's focus (D3): {r['after_press']}")
check(r["released"], "the capture ends with its last button")

if errors:
    print(f"FAIL: {len(errors)} check(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
