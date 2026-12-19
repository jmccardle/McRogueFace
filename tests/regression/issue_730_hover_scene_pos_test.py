"""Regression test for #730 (step 5): hover honours scene.pos and scene.visible (plan row 23).

render() draws every drawable offset by the scene's `pos` and draws nothing for an invisible
scene. Clicks honour both since step 4, but the hover walk ignored both: a drawable was
entered where it would be without scene.pos and not where it is drawn, click and hover
disagreed about one point, and an invisible scene still fired on_enter and set `hovered`.
"""
import sys
import mcrfpy
from mcrfpy import automation

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def move(x, y):
    automation.moveTo((x, y))


scene = mcrfpy.Scene("issue730_hover_scene_pos")
scene.activate()
move(799, 599)
log = []
frame = mcrfpy.Frame(pos=(0, 0), size=(50, 50))
frame.on_enter = lambda pos: log.append(("enter", int(pos.x), int(pos.y)))
frame.on_exit = lambda pos: log.append(("exit", int(pos.x), int(pos.y)))
frame.on_click = lambda pos, button, state: log.append(("click", int(pos.x), int(pos.y)))
scene.children.append(frame)

scene.pos = (100, 0)
move(10, 10)
check(log == [] and not frame.hovered,
      f"hovering where the frame would be without scene.pos enters nothing (got {log})")
move(110, 10)
check(log == [("enter", 110, 10)] and frame.hovered,
      f"hovering where the frame is drawn enters it, in game coordinates (got {log})")
log.clear()
automation.mouseDown((110, 10))
automation.mouseUp((110, 10))
check(log == [("click", 110, 10), ("click", 110, 10)],
      f"click and hover agree about the same point (got {log})")
log.clear()
move(10, 10)
check(log == [("exit", 10, 10)] and not frame.hovered,
      f"leaving the drawn frame exits it (got {log})")

# An invisible scene is not drawn: it takes no hover, and what it had hovered is exited.
scene.pos = (0, 0)
log.clear()
move(20, 20)
check(log == [("enter", 20, 20)], f"scene.pos back to 0: entered (got {log})")
scene.visible = False
log.clear()
move(25, 25)
check(log == [("exit", 25, 25)] and not frame.hovered,
      f"an invisible scene's hovered drawable is exited at the next motion (got {log})")
log.clear()
move(30, 30)
check(log == [] and not frame.hovered, f"an invisible scene takes no hover (got {log})")
scene.visible = True
move(35, 35)
check(log == [("enter", 35, 35)] and frame.hovered, f"visible again: hover reaches it (got {log})")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
