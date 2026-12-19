"""Regression test for #730 (step 5): hover comes from the one hit-test, with per-kind opacity.

Fails at 862946ef because the old hover walk ignored occlusion and exit order:
- a hover target covered by another hover target was entered too, and marked hovered (row 2);
- leaving a nested pair fired the parent's on_exit before the child's (pre-order walk);
  the plan's diff exits deepest first and enters outermost first (4.4);
- a drawable hidden while hovered kept hovered=True and never got on_exit (row 20).
Guards that pass either way pin what per-kind opacity must keep: a click-only drawable on
top does not block hover (row 14), and a hover-only one does not block clicks.
"""
import sys
import mcrfpy
from mcrfpy import automation

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def fresh(name):
    s = mcrfpy.Scene(name)
    s.activate()
    automation.moveTo((799, 599))
    return s


def hooks(d, name, log, move=False):
    d.on_enter = lambda pos: log.append(("enter", name))
    d.on_exit = lambda pos: log.append(("exit", name))
    if move:
        d.on_move = lambda pos: log.append(("move", name))


# 1. Row 2: the topmost hover target takes the hover; the one it covers is not entered.
s = fresh("h730_occlude")
log = []
below = mcrfpy.Frame(pos=(0, 0), size=(100, 100)); hooks(below, "below", log)
above = mcrfpy.Frame(pos=(50, 50), size=(100, 100)); hooks(above, "above", log)
s.children.append(below); s.children.append(above)
automation.moveTo((75, 75))
check(log == [("enter", "above")], f"1: only the top hover target is entered (got {log})")
check(above.hovered and not below.hovered, "1: only the top one is hovered")
log.clear()
automation.moveTo((25, 25))
check(log == [("exit", "above"), ("enter", "below")],
      f"1: moving off the top one exits it, then enters the one below (got {log})")

# 2. Row 14: a click-only drawable on top does not block hover below it, and is itself
#    marked hovered (it is transparent to hover: the passive set). The click goes to it.
s = fresh("h730_click_over_hover")
log = []
hover_t = mcrfpy.Frame(pos=(0, 0), size=(100, 100)); hooks(hover_t, "hover", log)
clicks = []
button = mcrfpy.Frame(pos=(20, 20), size=(40, 40))
button.on_click = lambda pos, b, st: clicks.append("button")
hover_t.on_click = lambda pos, b, st: clicks.append("hover")
s.children.append(hover_t); s.children.append(button)
automation.moveTo((30, 30))
check(log == [("enter", "hover")], f"2: hover passes the click-only drawable (got {log})")
check(button.hovered and hover_t.hovered, "2: both are hovered")
automation.click((30, 30))
check(clicks == ["button", "button"], f"2: the click stops at the click-only drawable (got {clicks})")

# 3. The reverse: a hover-only drawable on top takes the hover but not the click.
s = fresh("h730_hover_over_click")
log = []
clicks = []
target = mcrfpy.Frame(pos=(0, 0), size=(100, 100))
target.on_click = lambda pos, b, st: clicks.append("target")
highlight = mcrfpy.Frame(pos=(0, 0), size=(100, 100)); hooks(highlight, "highlight", log)
s.children.append(target); s.children.append(highlight)
automation.moveTo((50, 50))
check(log == [("enter", "highlight")], f"3: the hover-only drawable takes the hover (got {log})")
check(not target.hovered, "3: the covered click target is not hovered")
automation.click((50, 50))
check(clicks == ["target", "target"], f"3: the click passes the hover-only drawable (got {clicks})")

# 4. Nested: enter outermost first, exit deepest first; an ancestor stays entered while a
#    descendant is hovered; on_move goes to every node of the path that handles it.
s = fresh("h730_nested_order")
log = []
parent = mcrfpy.Frame(pos=(0, 0), size=(200, 200)); hooks(parent, "parent", log, move=True)
child = mcrfpy.Frame(pos=(50, 50), size=(50, 50)); hooks(child, "child", log, move=True)
parent.children.append(child)
s.children.append(parent)
automation.moveTo((75, 75))
check(log == [("enter", "parent"), ("enter", "child"), ("move", "parent"), ("move", "child")],
      f"4: entering both: parent, then child, then moves (got {log})")
log.clear()
automation.moveTo((150, 150))
check(log == [("exit", "child"), ("move", "parent")],
      f"4: leaving only the child keeps the parent entered (got {log})")
log.clear()
automation.moveTo((75, 75))
log.clear()
automation.moveTo((500, 500))
check(log == [("exit", "child"), ("exit", "parent")],
      f"4: leaving both exits the child first (got {log})")

# 5. Row 20: a drawable hidden while hovered gets its on_exit at the next pointer event.
s = fresh("h730_hidden")
log = []
f = mcrfpy.Frame(pos=(0, 0), size=(100, 100)); hooks(f, "f", log)
s.children.append(f)
automation.moveTo((50, 50))
f.visible = False
log.clear()
automation.moveTo((51, 51))
check(log == [("exit", "f")] and not f.hovered,
      f"5: hidden while hovered: on_exit at the next motion (got {log}, hovered={f.hovered})")
f.visible = True
log.clear()
automation.moveTo((52, 52))
check(log == [("enter", "f")], f"5: shown again: entered at the next motion (got {log})")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
