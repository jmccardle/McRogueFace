"""#729: hover callbacks that mutate the children being walked must not crash the engine.

PyScene::dispatch_hover walked the live children vectors while running on_enter/on_exit.
A callback that removed a child and dropped its last reference freed it mid-walk
(SIGILL in __cxa_pure_virtual); an append could reallocate the vector under the iterator.
A crash here kills the process, which the runner reports as a failure.
"""
import gc
import sys
import mcrfpy
from mcrfpy import automation

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)


def fresh_scene(name):
    scene = mcrfpy.Scene(name)
    scene.activate()
    automation.moveTo((799, 599)); mcrfpy.step(0.016)   # start away from everything
    return scene


def move(x, y):
    automation.moveTo((x, y)); mcrfpy.step(0.016)


# 1. The reported case: on_exit removes an unreferenced sibling while the walk is in its parent.
scene = fresh_scene("free_sibling")
panel = mcrfpy.Frame(pos=(0, 0), size=(800, 400)); scene.children.append(panel)
target = mcrfpy.Frame(pos=(50, 50), size=(50, 50)); panel.children.append(target)

def enter(pos):
    panel.children.append(mcrfpy.Frame(pos=(400, 300), size=(100, 50)))

def leave(pos):
    tip = panel.children[-1]
    panel.children.remove(tip)
    del tip

target.on_enter = enter
target.on_exit = leave
move(75, 75)
check(len(panel.children) == 2, f"1: tooltip not appended ({len(panel.children)})")
move(200, 75)
gc.collect()
check(len(panel.children) == 1, f"1: tooltip not removed ({len(panel.children)})")

# 2. on_exit removes the hovered drawable itself, and nothing else refers to it.
scene = fresh_scene("free_self")
panel = mcrfpy.Frame(pos=(0, 0), size=(800, 400)); scene.children.append(panel)
panel.children.append(mcrfpy.Frame(pos=(50, 50), size=(50, 50)))

def self_leave(pos):
    panel.children.remove(panel.children[0])

panel.children[0].on_exit = self_leave
move(75, 75)
move(200, 75)
check(len(panel.children) == 0, "2: self-removal did not happen")

# 3. Top level: on_exit removes a scene-level element that nothing else refers to.
scene = fresh_scene("free_top")
scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(100, 100)))
scene.children.append(mcrfpy.Frame(pos=(300, 300), size=(10, 10)))

def top_leave(pos):
    scene.children.remove(scene.children[1])

scene.children[0].on_exit = top_leave
move(50, 50)
move(200, 50)
check(len(scene.children) == 1, "3: top-level removal did not happen")

# 4. on_enter appends enough children to reallocate the vector being walked.
scene = fresh_scene("realloc")
panel = mcrfpy.Frame(pos=(0, 0), size=(800, 400)); scene.children.append(panel)
grow = mcrfpy.Frame(pos=(50, 50), size=(50, 50)); panel.children.append(grow)
panel.children.append(mcrfpy.Frame(pos=(60, 60), size=(10, 10)))   # visited after grow

def grow_enter(pos):
    for i in range(200):
        panel.children.append(mcrfpy.Frame(pos=(500 + i, 300), size=(1, 1)))

grow.on_enter = grow_enter
move(65, 65)
check(len(panel.children) == 202, f"4: expected 202 children, got {len(panel.children)}")

# 5. A sibling detached earlier in the same walk gets no hover events from it.
scene = fresh_scene("detached")
panel = mcrfpy.Frame(pos=(0, 0), size=(800, 400)); scene.children.append(panel)
a = mcrfpy.Frame(pos=(50, 50), size=(50, 50)); panel.children.append(a)
b = mcrfpy.Frame(pos=(150, 50), size=(50, 50)); panel.children.append(b)
b_events = []
b.on_enter = lambda pos: b_events.append("enter")

def a_leave(pos):
    panel.children.remove(b)

a.on_exit = a_leave
move(75, 75)
move(175, 75)   # leaves a (removes b) and is over b in the same walk
check(b_events == [], f"5: detached sibling got {b_events}")
check(not b.hovered, "5: detached sibling marked hovered")

# 6. GridView children: on_exit removes an unreferenced sibling overlay child.
scene = fresh_scene("grid_children")
grid = mcrfpy.Grid(grid_size=(20, 20), pos=(0, 0), size=(320, 320),
                   texture=mcrfpy.default_texture)
scene.children.append(grid)
g_target = mcrfpy.Frame(pos=(16, 16), size=(32, 32)); grid.children.append(g_target)
grid.children.append(mcrfpy.Frame(pos=(200, 200), size=(16, 16)))

def g_leave(pos):
    grid.children.remove(grid.children[1])

g_target.on_exit = g_leave
move(30, 30)
move(100, 30)
check(len(grid.children) == 1, "6: grid child removal did not happen")

if failures:
    for f in failures:
        print("FAIL:", f)
    sys.exit(1)
print("PASS")
sys.exit(0)
