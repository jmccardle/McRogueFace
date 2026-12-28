"""#812: clicks, hover, the wheel and drags under a turned parent follow the turned children.

Children are drawn in the parent's local (turned) frame on every path (plain, clip_children,
cache_subtree, shader, opacity group), and the hit test goes through the same space:

  * a click at child.to_global(p) reaches the child, in every mode, under a turned parent and
    under nested turned parents; a click at the old upright place (the unrotated box's top-left
    + the child's pos) misses;
  * hover enters at the turned place and not at the upright one; on_scroll likewise;
  * a child overflowing a plain turned Frame is clickable where it is drawn; under
    clip_children it is neither drawn nor hit;
  * a draggable child of a turned parent keeps the grabbed point under the pointer.

Run with a display.
"""
import math
import sys

import mcrfpy
from mcrfpy import automation

PASSTHROUGH = """
void main() {
    mcrf_out = texture(mcrf_texture, mcrf_uv);
}
"""
SHADER = mcrfpy.Shader(PASSTHROUGH)
P = mcrfpy.InputState.PRESSED

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)
        print("  FAIL: " + msg)
    return cond


scene = mcrfpy.Scene("issue_812_hit")
mcrfpy.current_scene = scene


def clear_scene():
    while len(scene.children):
        scene.children.pop()
    automation.moveTo((1000, 760))


def turn(pos, origin, rotation, local):
    a = math.radians(rotation)
    dx, dy = local[0] - origin[0], local[1] - origin[1]
    return (pos[0] + math.cos(a) * dx - math.sin(a) * dy,
            pos[1] + math.sin(a) * dx + math.cos(a) * dy)


def near(a, b, tol):
    return abs(a[0] - b[0]) <= tol and abs(a[1] - b[1]) <= tol


def press(pt):
    automation.mouseDown(pt)
    automation.mouseUp(pt)


def set_mode(f, mode):
    if mode == "clip_children":
        f.clip_children = True
    elif mode == "cache_subtree":
        f.cache_subtree = True
    elif mode == "shader":
        f.shader = SHADER
    elif mode == "opacity":
        f.opacity = 0.5


MODES = ("plain", "clip_children", "cache_subtree", "shader", "opacity")

print("1. clicks and hover reach the turned child in every mode; the upright place misses")
for mode in MODES:
    for rotation, origin in ((90.0, (0.0, 0.0)), (30.0, (100.0, 70.0)), (180.0, (100.0, 70.0))):
        clear_scene()
        tag = f"{mode} rot={rotation:g} origin={origin}"
        parent = mcrfpy.Frame(pos=(400, 330), size=(200, 140))
        parent.origin = origin
        parent.rotation = rotation
        set_mode(parent, mode)
        child = mcrfpy.Frame(pos=(150, 10), size=(40, 20))
        log = []
        child.on_click = lambda pos, button, action: log.append(("click", action)) or True
        child.on_enter = lambda pos: log.append(("enter",))
        child.on_exit = lambda pos: log.append(("exit",))
        child.on_scroll = lambda pos, delta: log.append(("scroll",)) or True
        parent.children.append(child)
        scene.children.append(parent)

        turned = turn((parent.x, parent.y), origin, rotation, (170, 20))   # the child's centre
        check(near(tuple(child.to_global((20, 10))), turned, 0.01),
              f"{tag}: child.to_global(centre) {tuple(child.to_global((20, 10)))} != {turned}")
        # the upright place: the unrotated box's top-left + the child's centre
        upright = (parent.x - origin[0] + 170, parent.y - origin[1] + 20)

        automation.moveTo(turned)
        check(log == [("enter",)] and child.hovered, f"{tag}: hover enters at the turned place (got {log})")
        log.clear()
        press(turned)
        check(("click", P) in log, f"{tag}: a click at the turned place reaches the child (got {log})")
        log.clear()
        automation.scroll(1, pos=turned)
        check(("scroll",) in log, f"{tag}: the wheel at the turned place reaches the child (got {log})")
        log.clear()
        if not near(upright, turned, 30):
            automation.moveTo(upright)
            check(not child.hovered, f"{tag}: the child is not hovered at its old upright place")
            log.clear()
            press(upright)
            check(not any(e[0] == "click" for e in log),
                  f"{tag}: a click at the old upright place {upright} reaches the child (got {log})")
            log.clear()

print("2. nested turned parents")
for inner_mode in ("plain", "cache_subtree"):
    clear_scene()
    a = mcrfpy.Frame(pos=(400, 300), size=(240, 200))
    a.rotation = 30
    b = mcrfpy.Frame(pos=(120, 100), size=(100, 80))
    b.origin = (50, 40)
    b.rotation = 45
    set_mode(b, inner_mode)
    c = mcrfpy.Frame(pos=(10, 10), size=(30, 20))
    hits = []
    c.on_click = lambda pos, button, action: hits.append(action) or True
    b.children.append(c)
    a.children.append(b)
    scene.children.append(a)
    want = turn((a.x, a.y), (0, 0), 30, turn((b.x, b.y), (50, 40), 45, (25, 20)))
    check(near(tuple(c.to_global((15, 10))), want, 0.01), f"nested {inner_mode}: to_global {c.to_global((15, 10))} != {want}")
    press(want)
    check(P in hits, f"nested {inner_mode}: a click at the leaf's turned centre {want} reaches it")

print("3. overflow: a plain turned Frame's overflowing child is clickable; clip_children hides it")
for mode in ("plain", "clip_children"):
    clear_scene()
    panel = mcrfpy.Frame(pos=(400, 300), size=(100, 60))
    panel.rotation = 90
    set_mode(panel, mode)
    tip = mcrfpy.Frame(pos=(120, 10), size=(40, 30))      # past the box's right edge
    hits = []
    tip.on_click = lambda pos, button, action: hits.append(action) or True
    panel.children.append(tip)
    scene.children.append(panel)
    pt = turn((panel.x, panel.y), (0, 0), 90, (140, 25))
    press(pt)
    if mode == "plain":
        check(P in hits, f"overflow plain: the overflowing child is clickable at its turned place {pt}")
    else:
        check(not hits, f"overflow clip_children: the clipped child is hit at {pt}")

print("4. a draggable child of a turned parent keeps the grabbed point under the pointer")
for rotation in (90.0, 30.0):
    clear_scene()
    parent = mcrfpy.Frame(pos=(400, 300), size=(300, 200))
    parent.rotation = rotation
    item = mcrfpy.Frame(pos=(20, 20), size=(40, 40))
    item.draggable = True
    parent.children.append(item)
    scene.children.append(parent)
    grab = tuple(item.to_global((10, 10)))
    automation.mouseDown(grab)
    check(mcrfpy.mouse.capture is item, f"drag rot={rotation:g}: a press on the turned child captures it")
    to = (grab[0] + 20, grab[1] + 15)
    automation.moveTo(to)
    automation.mouseUp(to)
    # the screen delta (20, 15), in the turned parent's frame
    a = math.radians(rotation)
    want = (20 + math.cos(a) * 20 + math.sin(a) * 15, 20 - math.sin(a) * 20 + math.cos(a) * 15)
    check(near((item.x, item.y), want, 0.6), f"drag rot={rotation:g}: item moved to {(item.x, item.y)}, want {want}")
    check(near(tuple(item.to_global((10, 10))), to, 0.6),
          f"drag rot={rotation:g}: the grabbed point is at {tuple(item.to_global((10, 10)))}, not under the pointer {to}")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
