"""Regression test for #730 (step 4): clicks honour scene.pos and scene.visible (plan row 23).

render() draws every drawable offset by the scene's `pos`, and draws nothing for an invisible
scene; the click hit-test ignored both, so a click on a drawn drawable missed it, a click
where it was not drawn hit it, and an invisible scene still took clicks.
"""
import sys
import mcrfpy
from mcrfpy import automation

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


scene = mcrfpy.Scene("issue730_scene_pos")
scene.activate()
log = []
frame = mcrfpy.Frame(pos=(0, 0), size=(50, 50))
frame.on_click = lambda pos, button, state: log.append((int(pos.x), int(pos.y), state))
scene.children.append(frame)

scene.pos = (100, 0)
automation.mouseDown((110, 10))
automation.mouseUp((110, 10))
check([e[:2] for e in log] == [(110, 10), (110, 10)],
      f"a click where the frame is drawn (scene.pos applied) hits it, in game coordinates (got {log})")
log.clear()
automation.click((10, 10))
check(log == [], f"a click where the frame would be without scene.pos misses (got {log})")

scene.pos = (0, 0)
scene.visible = False
log.clear()
automation.click((10, 10))
check(log == [], f"an invisible scene takes no clicks (got {log})")
scene.visible = True
log.clear()
automation.click((10, 10))
check(len(log) == 2, f"visible again: clicks reach it (got {log})")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
