"""Regression test for #730 (step 7): the focus API and when the focus ends.

- drawable.focus(), drawable.unfocus(), drawable.focused, scene.focused (get and set);
- on_focus() / on_unfocus(), property or subclass method, take no arguments; their return
  value is not read; when the focus moves, the old drawable's on_unfocus runs first;
- focus() on a drawable not in a scene (or hidden) raises RuntimeError; scene.focused = d
  for a d outside that scene raises ValueError; anything but a drawable or None, TypeError;
- the focus ends, with on_unfocus, when the focused drawable is removed (itself or an
  ancestor) or hidden (itself or an ancestor): found on the next key, press, or read of
  focused / scene.focused (review S6; no Python runs from the removal itself);
- each scene remembers its focus (plan 5): leaving the scene fires on_unfocus, making it
  current again fires on_focus, unless the drawable was removed or hidden meanwhile (then the
  focus is cleared, with nothing more owed);
- a focused drawable that is removed gets no more keys.
"""
import sys
import mcrfpy
from mcrfpy import automation

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


log = []
scene = mcrfpy.Scene("t730_focus_state")
scene.activate()


def watch(d, name):
    d.on_focus = lambda: log.append(("focus", name)) or True   # return value not read
    d.on_unfocus = lambda: log.append(("unfocus", name))
    d.on_key = lambda key, state: log.append(("key", name, state))
    return d


def reset():
    while len(scene.children):
        scene.children.pop()
    log.clear()


# --- the API --------------------------------------------------------------------------------
reset()
a = watch(mcrfpy.Frame(pos=(0, 0), size=(10, 10)), "a")
b = watch(mcrfpy.Caption(text="b", pos=(20, 0)), "b")
scene.children.append(a)
scene.children.append(b)
check(scene.focused is None and not a.focused, "nothing is focused at first")
check(a.focus() is None, "focus() returns None")
check(scene.focused is a and a.focused and not b.focused, "focus() focuses it")
check(log == [("focus", "a")], "on_focus ran once: %r" % log)
a.focus()
check(log == [("focus", "a")], "focus() on the focused drawable fires nothing: %r" % log)
scene.focused = b
check(scene.focused is b and b.focused and not a.focused, "scene.focused = b moves the focus")
check(log == [("focus", "a"), ("unfocus", "a"), ("focus", "b")],
      "the old focus's on_unfocus runs before the new one's on_focus: %r" % log)
a.unfocus()
check(scene.focused is b, "unfocus() on a drawable that is not focused changes nothing")
b.unfocus()
check(scene.focused is None and log[-1] == ("unfocus", "b"), "unfocus() clears its own focus")
scene.focused = a
scene.focused = None
check(scene.focused is None and log[-1] == ("unfocus", "a"), "scene.focused = None clears it")

# Every drawable type can be focused.
for d in (mcrfpy.Sprite(pos=(0, 0)), mcrfpy.Circle(radius=5), mcrfpy.Line(start=(0, 0), end=(5, 5)),
          mcrfpy.Arc(radius=5), mcrfpy.Grid(grid_size=(2, 2)), mcrfpy.Caption(text="c")):
    scene.children.append(d)
    d.focus()
    check(scene.focused is d, "%s can be focused" % type(d).__name__)
    scene.children.remove(d)
check(scene.focused is None, "removing the focused drawable clears scene.focused")

# --- errors ----------------------------------------------------------------------------------
loose = mcrfpy.Frame()
try:
    loose.focus()
    check(False, "focus() on a drawable not in a scene raised nothing")
except RuntimeError:
    check(True, "focus() on a drawable not in a scene raises RuntimeError")
check(loose.unfocus() is None and not loose.focused, "unfocus()/focused on a loose drawable")
other = mcrfpy.Scene("t730_focus_state_other")
elsewhere = mcrfpy.Frame()
other.children.append(elsewhere)
try:
    scene.focused = elsewhere
    check(False, "scene.focused = a drawable of another scene raised nothing")
except ValueError:
    check(True, "scene.focused = a drawable of another scene raises ValueError")
try:
    scene.focused = loose
    check(False, "scene.focused = a loose drawable raised nothing")
except ValueError:
    check(True, "scene.focused = a loose drawable raises ValueError")
for bad in (42, "a", scene):
    try:
        scene.focused = bad
        check(False, "scene.focused = %r raised nothing" % (bad,))
    except TypeError:
        check(True, "scene.focused = %r raises TypeError" % (bad,))
hidden = mcrfpy.Frame(visible=False)
scene.children.append(hidden)
try:
    hidden.focus()
    check(False, "focus() on a hidden drawable raised nothing")
except RuntimeError:
    check(True, "focus() on a hidden drawable raises RuntimeError")
scene.children.remove(hidden)
try:
    mcrfpy.Frame().on_focus = 3
    check(False, "on_focus = 3 raised nothing")
except TypeError:
    check(True, "on_focus = a non-callable raises TypeError")
f = mcrfpy.Frame()
f.on_key = print
f.on_key = None
check(f.on_key is None and f.on_text is None and f.on_focus is None and f.on_unfocus is None,
      "the four handlers read back None when unset")

# --- removal ---------------------------------------------------------------------------------
reset()
box = mcrfpy.Frame(pos=(0, 0), size=(100, 100))
field = watch(mcrfpy.Frame(pos=(0, 0), size=(10, 10)), "field")
box.children.append(field)
scene.children.append(box)
field.focus()
log.clear()
box.children.remove(field)
check(log == [], "no Python runs from the removal itself: %r" % log)
check(not field.focused, "a removed drawable is not focused")
check(scene.focused is None, "scene.focused is None after the removal")
check(log == [("unfocus", "field")], "on_unfocus ran once the removal was seen: %r" % log)
automation.keyDown("a")
automation.keyUp("a")
check(("key", "field", mcrfpy.InputState.PRESSED) not in [tuple(e) for e in log],
      "a removed drawable gets no keys: %r" % log)

# An ancestor removed: the next key finds it, fires on_unfocus, and delivers nothing.
box.children.append(field)
field.focus()
log.clear()
scene.children.remove(box)
automation.keyDown("b")
check(log == [("unfocus", "field")], "the next key ends the focus of a removed subtree: %r" % log)
automation.keyUp("b")

# An ancestor removed: the next press finds it.
scene.children.append(box)
field.focus()
log.clear()
scene.children.remove(box)
automation.mouseDown((500, 500))
automation.mouseUp((500, 500))
check(log == [("unfocus", "field")], "the next press ends the focus of a removed subtree: %r" % log)

# --- hidden ----------------------------------------------------------------------------------
reset()
scene.children.append(box)
field.focus()
log.clear()
field.visible = False
check(scene.focused is None and log == [("unfocus", "field")],
      "hiding the focused drawable ends its focus: %r" % log)
field.visible = True
field.focus()
log.clear()
box.visible = False
automation.keyDown("c")
automation.keyUp("c")
check(log == [("unfocus", "field")], "hiding an ancestor ends the focus at the next key: %r" % log)
box.visible = True
check(scene.focused is None, "showing it again does not bring the focus back")

# --- scene switch: each scene remembers its focus --------------------------------------------
field.focus()
log.clear()
other.activate()
check(log == [("unfocus", "field")], "switching scenes fires on_unfocus at the switch: %r" % log)
check(scene.focused is field and field.focused, "the old scene remembers its focus")
log.clear()
automation.keyDown("d")
automation.keyUp("d")
check(log == [], "a remembered focus in a scene that is not current gets no keys: %r" % log)
scene.activate()
check(log == [("focus", "field")], "coming back restores it, with on_focus: %r" % log)
check(scene.focused is field, "scene.focused is the restored drawable")
log.clear()
automation.keyDown("e")
check(log == [("key", "field", mcrfpy.InputState.PRESSED)], "keys reach it again: %r" % log)
automation.keyUp("e")

log.clear()
other.activate(mcrfpy.Transition.FADE, 0.1)
for _ in range(20):
    mcrfpy.step(0.016)
check(mcrfpy.current_scene is other, "the transition finished")
check(log == [("unfocus", "field")], "a scene transition unfocuses the old scene's focus: %r" % log)
log.clear()
scene.activate(mcrfpy.Transition.FADE, 0.1)
for _ in range(20):
    mcrfpy.step(0.016)
check(log == [("focus", "field")], "a transition back restores it: %r" % log)

# Focusing in a scene that is not current: remembered, on_focus when it becomes current.
other_field = watch(mcrfpy.Frame(pos=(0, 0), size=(10, 10)), "other_field")
other.children.append(other_field)
log.clear()
other.focused = other_field
check(other.focused is other_field and log == [],
      "scene.focused on a scene that is not current records it, no on_focus yet: %r" % log)
other.activate()
check(log == [("unfocus", "field"), ("focus", "other_field")],
      "activating it delivers the focus: %r" % log)
scene.activate()

# Removed or hidden while its scene was away: not restored, and owed nothing more.
for how in ("removed", "hidden", "ancestor hidden"):
    field.focus()
    other.activate()
    if how == "removed":
        box.children.remove(field)
    elif how == "hidden":
        field.visible = False
    else:
        box.visible = False
    log.clear()
    scene.activate()
    check(("focus", "field") not in log, "a focus %s while away is not restored: %r" % (how, log))
    check(scene.focused is None, "and is cleared (%s)" % how)
    check(("unfocus", "field") not in log, "its on_unfocus ran at the leave, not again: %r" % log)
    if how == "removed":
        box.children.append(field)
    field.visible = True
    box.visible = True

# The scene's own on_unfocus order: on_exit of the scene comes after the focus sweep, and
# on_focus after its on_enter.
class Watched(mcrfpy.Scene):
    def on_enter(self):
        log.append(("scene_enter",))

    def on_exit(self):
        log.append(("scene_exit",))


ws = Watched("t730_focus_state_watched")
wf = watch(mcrfpy.Frame(pos=(0, 0), size=(10, 10)), "wf")
ws.children.append(wf)
ws.activate()
wf.focus()
log.clear()
scene.activate()
check(log == [("unfocus", "wf"), ("scene_exit",)],
      "the focus is suspended while the old scene is still current: %r" % log)
log.clear()
ws.activate()
check(log == [("scene_enter",), ("focus", "wf")], "restored after the scene's on_enter: %r" % log)
scene.activate()

# --- a subclass's on_focus / on_unfocus methods ----------------------------------------------
class Focusy(mcrfpy.Frame):
    def on_focus(self):
        log.append(("Focusy.focus",))

    def on_unfocus(self):
        log.append(("Focusy.unfocus",))


reset()
fz = Focusy(pos=(0, 0), size=(5, 5))
scene.children.append(fz)
fz.focus()
fz.unfocus()
check(log == [("Focusy.focus",), ("Focusy.unfocus",)], "subclass methods run: %r" % log)

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
