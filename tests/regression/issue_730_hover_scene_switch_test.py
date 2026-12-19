"""Regression test for #730 (step 5): a scene switch ends the old scene's hover and capture.

Hover and the mouse capture are per window, so a scene switch must end them for the scene
being left (plan 4.4, 4.5; review S9; row 21): at the switch, while the old scene is still
current, every drawable it had hovered gets on_exit (deepest first, at the last pointer
position), then the capture's holder gets the release of each button it holds. The next
motion enters the new scene's drawables.

Fails at 862946ef: activate() left the old scene's drawables hovered with no on_exit, and the
capture held, so the old scene's holder received the release made in the new scene.
"""
import sys
import mcrfpy
from mcrfpy import automation

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


S = mcrfpy.InputState
log = []

a = mcrfpy.Scene("h730_switch_a")
b = mcrfpy.Scene("h730_switch_b")
a.activate()
automation.moveTo((799, 599))

panel = mcrfpy.Frame(pos=(0, 0), size=(300, 300))
panel.on_enter = lambda pos: log.append(("enter", "panel"))
panel.on_exit = lambda pos: log.append(("exit", "panel", int(pos.x), int(pos.y)))
button = mcrfpy.Frame(pos=(50, 50), size=(100, 100))
button.on_enter = lambda pos: log.append(("enter", "button"))
button.on_exit = lambda pos: log.append(("exit", "button", int(pos.x), int(pos.y)))


def button_click(pos, btn, state):
    log.append(("click", "button", "press" if state == S.PRESSED else "release"))
    return True   # consumes the press: the button holds the capture


button.on_click = button_click
panel.children.append(button)
a.children.append(panel)

other = mcrfpy.Frame(pos=(0, 0), size=(300, 300))
other.on_enter = lambda pos: log.append(("enter", "other"))
other.on_click = lambda pos, btn, state: log.append(("click", "other"))
b.children.append(other)

automation.moveTo((100, 100))
automation.mouseDown((100, 100))
check(mcrfpy.mouse.capture is button, "the button holds the capture after its consumed press")
log.clear()

b.activate()
check(log == [("exit", "button", 100, 100), ("exit", "panel", 100, 100), ("click", "button", "release")],
      f"the switch exits the old scene's hover, deepest first, then releases the capture (got {log})")
check(not panel.hovered and not button.hovered, "the old scene's drawables are not hovered")
check(mcrfpy.mouse.capture is None, f"the capture ended at the switch (got {mcrfpy.mouse.capture})")

log.clear()
automation.mouseUp((100, 100))
check(log == [("click", "other")], f"the later release is an ordinary event of the new scene (got {log})")
log.clear()
automation.moveTo((101, 101))
check(log == [("enter", "other")] and other.hovered,
      f"the next motion enters the new scene's drawable (got {log})")

# Switching back: the same sweep in the other direction; nothing is held.
log.clear()
mcrfpy.current_scene = a
check(log == [] and not other.hovered,
      f"current_scene = ... sweeps too (other has no on_exit; got {log}, hovered={other.hovered})")
automation.moveTo((100, 100))
check(log == [("enter", "panel"), ("enter", "button")], f"back in a: entered again (got {log})")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
