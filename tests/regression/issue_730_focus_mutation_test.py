"""Regression test for #730 (step 7): handlers that change the tree or the focus while a key,
text, focus or unfocus event is being delivered. Run under ASan as well (no use after free).

- an on_key that removes its own drawable, its parent, or clears the scene: the bubble stops
  at the broken link (plan 3.3, review S3), and the removed drawables are not called again;
- an on_key that moves the focus elsewhere: the rest of THIS key still bubbles from where it
  was (the path was fixed when the key arrived), the next key goes to the new focus;
- an on_unfocus that focuses another drawable, re-focuses itself, or removes itself; an
  on_focus that removes itself or clears the scene; one that switches scenes;
- a drawable dropped by every Python reference while focused (the scene holds only a weak
  reference to it): no callback, no crash.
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


log = []
scene = mcrfpy.Scene("t730_focus_mut")
scene.activate()


def reset():
    while len(scene.children):
        scene.children.pop()
    log.clear()
    scene.on_key = None


def key(k="a"):
    automation.keyDown(k)
    automation.keyUp(k)


def chain():
    outer = mcrfpy.Frame(pos=(0, 0), size=(300, 300))
    mid = mcrfpy.Frame(pos=(0, 0), size=(200, 200))
    inner = mcrfpy.Frame(pos=(0, 0), size=(100, 100))
    outer.children.append(mid)
    mid.children.append(inner)
    scene.children.append(outer)
    for d, n in ((outer, "outer"), (mid, "mid"), (inner, "inner")):
        d.on_key = (lambda n: lambda k, s: log.append(n) if s == mcrfpy.InputState.PRESSED else None)(n)
    return outer, mid, inner


# --- on_key removes things -------------------------------------------------------------------
reset()
outer, mid, inner = chain()
inner.on_key = lambda k, s: (log.append("inner"), mid.children.remove(inner)) and None
inner.focus()
automation.keyDown("a")
check(log == ["inner"], "an on_key that removes its drawable stops the bubble: %r" % log)
automation.keyUp("a")
check(scene.focused is None, "and the focus has ended")

reset()
outer, mid, inner = chain()
mid.on_key = lambda k, s: (log.append("mid"), outer.children.remove(mid)) and None
inner.focus()
automation.keyDown("a")
check(log == ["inner", "mid"], "an on_key that removes its own drawable stops above it: %r" % log)
automation.keyUp("a")

reset()
outer, mid, inner = chain()
inner.on_key = lambda k, s: (log.append("inner"), scene.children.clear()) and None
inner.focus()
del outer, mid
automation.keyDown("a")
check(log == ["inner", "mid"],
      "an on_key that clears the scene: mid is still inner's parent, outer left the scene: %r" % log)
automation.keyUp("a")
del inner
gc.collect()
key()
check(log == ["inner", "mid"], "keys after the clear reach nothing: %r" % log)

# --- on_key moves the focus ------------------------------------------------------------------
reset()
outer, mid, inner = chain()
other = mcrfpy.Frame(pos=(0, 0), size=(5, 5))
other.on_key = lambda k, s: log.append("other") if s == mcrfpy.InputState.PRESSED else None
scene.children.append(other)
inner.on_key = lambda k, s: (log.append("inner"), other.focus()) and None if s == mcrfpy.InputState.PRESSED else None
inner.focus()
automation.keyDown("a")
check(log == ["inner", "mid", "outer"], "the key in progress finishes its own path: %r" % log)
automation.keyUp("a")
log.clear()
key()
check(log == ["other"], "the next key goes to the new focus: %r" % log)

# --- on_unfocus / on_focus that change things ------------------------------------------------
reset()
a = mcrfpy.Frame(pos=(0, 0), size=(10, 10))
b = mcrfpy.Frame(pos=(20, 0), size=(10, 10))
c = mcrfpy.Frame(pos=(40, 0), size=(10, 10))
for d, n in ((a, "a"), (b, "b"), (c, "c")):
    scene.children.append(d)
    d.on_focus = (lambda n: lambda: log.append("focus " + n))(n)
    d.on_unfocus = (lambda n: lambda: log.append("unfocus " + n))(n)

a.focus()
a.on_unfocus = lambda: (log.append("unfocus a"), c.focus())
log.clear()
b.focus()
check(scene.focused is c, "an on_unfocus that focuses c wins: %r" % (scene.focused,))
check(log == ["unfocus a", "focus c"],
      "b, replaced before its turn, gets no on_focus (nor on_unfocus): %r" % log)

a.on_unfocus = lambda: log.append("unfocus a")
c.on_unfocus = lambda: (log.append("unfocus c"), c.focus())
log.clear()
b.focus()
check(scene.focused is c and log == ["unfocus c", "focus c"],
      "an on_unfocus that takes the focus back keeps it: %r / %r" % (log, scene.focused))
c.on_unfocus = lambda: (log.append("unfocus c"), scene.children.remove(c))
log.clear()
b.focus()
check(scene.focused is b and log == ["unfocus c", "focus b"],
      "an on_unfocus that removes its drawable: %r" % log)

b.on_unfocus = lambda: log.append("unfocus b")
a.on_focus = lambda: (log.append("focus a"), scene.children.remove(a))
log.clear()
a.focus()
check(scene.focused is None, "an on_focus that removes its drawable leaves no focus behind")
check(log == ["unfocus b", "focus a", "unfocus a"], "...and its on_unfocus runs once found: %r" % log)

reset()
d = mcrfpy.Frame(pos=(0, 0), size=(10, 10))
scene.children.append(d)
d.on_focus = lambda: scene.children.clear()
d.focus()
del d
gc.collect()
check(scene.focused is None, "an on_focus that clears the scene")

reset()
s2 = mcrfpy.Scene("t730_focus_mut_2")
d = mcrfpy.Frame(pos=(0, 0), size=(10, 10))
scene.children.append(d)
d.on_focus = lambda: s2.activate()
d.focus()
check(mcrfpy.current_scene is s2, "an on_focus that switches scenes")
check(scene.focused is d and d.focused, "the old scene remembers the focus it was given")
scene.activate()

# Unfocus that switches scenes while a click moves the focus.
reset()
p = mcrfpy.Frame(pos=(0, 0), size=(50, 50))
q = mcrfpy.Frame(pos=(100, 0), size=(50, 50))
for d in (p, q):
    d.on_click = lambda pos, button, state: log.append("click") or True
    d.on_key = lambda k, s: True
    scene.children.append(d)
p.focus()
p.on_unfocus = lambda: s2.activate()
automation.mouseDown((120, 20))
automation.mouseUp((120, 20))
check(mcrfpy.current_scene is s2, "an on_unfocus run by a press switched scenes")
check("click" not in log, "the press is not delivered to a scene that is no longer current: %r" % log)
check(mcrfpy.mouse.capture is None, "and nothing of the old scene holds the mouse")
scene.activate()

# --- the focused drawable loses its last Python reference ------------------------------------
reset()
holder = mcrfpy.Frame(pos=(0, 0), size=(100, 100))
scene.children.append(holder)
x = mcrfpy.Frame(pos=(0, 0), size=(10, 10))
x.on_unfocus = lambda: log.append("never")
holder.children.append(x)
x.focus()
holder.children.remove(x)
del x
gc.collect()
check(scene.focused is None, "a focused drawable that no longer exists is not focused")
key()
check(log == [], "and nothing is called: %r" % log)

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
