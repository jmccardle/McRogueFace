"""Regression test for #730 (step 5): hover handlers that change the tree, or move the pointer.

The hover diff commits the new state (path, passive set, `hovered` bits) before any callback
runs, then delivers exits (deepest first) and enters (outermost first). The dispatch holds the
nodes it delivers to, so a handler may remove anything, itself or its parent included
(run this under ASan too). An enter or move goes only to a node still attached under the scene;
an exit goes to every node that left and still exists, attached or not (row 20).

Fails at 862946ef:
- a drawable removed while hovered (its parent removed by its own on_enter) never got on_exit;
- leaving a nested pair whose child's on_exit removes the parent ran the parent's on_exit first
  (pre-order walk), so the child's handler removed a node that had already been exited;
- an automation.moveTo inside on_enter (a nested hover event) was followed by the outer walk's
  on_move to the node the nested event had just exited (review S2).
"""
import gc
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


def hooks(d, name, log):
    d.on_enter = lambda pos: log.append(("enter", name))
    d.on_exit = lambda pos: log.append(("exit", name))


# 1. on_enter removes its own parent from the scene. Both stay alive (referenced here): they
#    were hovered and are removed, so they get on_exit at the next motion (row 20).
s = fresh("h730_mut_enter_parent")
log = []
parent = mcrfpy.Frame(pos=(0, 0), size=(200, 200)); hooks(parent, "parent", log)
child = mcrfpy.Frame(pos=(50, 50), size=(50, 50))
child.on_exit = lambda pos: log.append(("exit", "child"))


def child_enter(pos):
    log.append(("enter", "child"))
    s.children.remove(parent)


child.on_enter = child_enter
parent.children.append(child)
s.children.append(parent)
automation.moveTo((75, 75))
check(log == [("enter", "parent"), ("enter", "child")], f"1: both entered (got {log})")
check(len(s.children) == 0, "1: the parent was removed")
log.clear()
automation.moveTo((76, 76))
check(log == [("exit", "child"), ("exit", "parent")],
      f"1: the removed pair is exited at the next motion, deepest first (got {log})")
check(not parent.hovered and not child.hovered, "1: neither is hovered any more")

# 2. The same with no reference left: the hover state holds none, nothing to exit, no crash.
s = fresh("h730_mut_enter_parent_unref")
p2 = mcrfpy.Frame(pos=(0, 0), size=(200, 200))
c2 = mcrfpy.Frame(pos=(50, 50), size=(50, 50))
c2.on_enter = lambda pos: s.children.remove(s.children[0])
p2.children.append(c2)
s.children.append(p2)
del p2, c2
automation.moveTo((75, 75))
gc.collect()
automation.moveTo((76, 76))
automation.moveTo((500, 500))
check(len(s.children) == 0, "2: removed, and nothing crashed")

# 3. Leaving a nested pair: the child's on_exit removes the parent (and with it the child).
#    The child exits first, then the parent, detached by then, still gets its on_exit.
s = fresh("h730_mut_exit_parent")
log = []
parent = mcrfpy.Frame(pos=(0, 0), size=(200, 200)); hooks(parent, "parent", log)
child = mcrfpy.Frame(pos=(50, 50), size=(50, 50))
child.on_enter = lambda pos: log.append(("enter", "child"))


def child_exit(pos):
    log.append(("exit", "child"))
    if parent in s.children:
        s.children.remove(parent)


child.on_exit = child_exit
parent.children.append(child)
s.children.append(parent)
automation.moveTo((75, 75))
log.clear()
automation.moveTo((500, 500))
check(log == [("exit", "child"), ("exit", "parent")],
      f"3: the child exits (removing its parent), then the parent (got {log})")
check(len(s.children) == 0, "3: the parent was removed")

# 4. on_exit removes the drawable itself, its last reference: no crash, no stray events.
s = fresh("h730_mut_exit_self")
holder = mcrfpy.Frame(pos=(0, 0), size=(400, 400)); s.children.append(holder)
holder.children.append(mcrfpy.Frame(pos=(50, 50), size=(50, 50)))
holder.children[0].on_exit = lambda pos: holder.children.remove(holder.children[0])
holder.children[0].on_enter = lambda pos: None
automation.moveTo((75, 75))
automation.moveTo((300, 300))
gc.collect()
automation.moveTo((75, 75))
check(len(holder.children) == 0, "4: self-removal happened, and nothing crashed")

# 5. A nested hover event inside on_enter (review S2): the outer dispatch stops delivering once
#    a nested event has replaced the hover state; it does not send on_move to a node the nested
#    event exited, and the state is the nested one.
s = fresh("h730_mut_nested_move")
log = []
f = mcrfpy.Frame(pos=(0, 0), size=(100, 100))


def f_enter(pos):
    log.append(("enter", "f"))
    automation.moveTo((500, 500))


f.on_enter = f_enter
f.on_exit = lambda pos: log.append(("exit", "f"))
f.on_move = lambda pos: log.append(("move", "f"))
s.children.append(f)
automation.moveTo((50, 50))
check(log == [("enter", "f"), ("exit", "f")],
      f"5: enter, then the nested event's exit, and no stale move (got {log})")
check(not f.hovered, "5: the nested state stands: not hovered")
log.clear()
automation.moveTo((50, 50))
check(log[:1] == [("enter", "f")], f"5: hovering again enters it again (got {log})")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
