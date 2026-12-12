"""A scene transition in progress is ended by an immediate scene change and by unregistering
one of its two scenes (found by the cookbook launcher, #720).

Before the fix a transition always ran to its end and then made its target the current
scene, whatever had happened meanwhile:

* `mcrfpy.current_scene = c` during a fade from a to b was overwritten by b when the fade
  ended;
* `b.unregister()` during a fade to b left the engine with an unregistered current scene:
  a null Scene, and a segfault at the next key event or draw.
"""
import sys

import mcrfpy
from mcrfpy import automation


def scene(name):
    s = mcrfpy.Scene(name)
    s.children.append(mcrfpy.Frame(pos=(10, 10), size=(50, 50)))
    return s


def fail(message):
    print("FAIL: " + message)
    sys.exit(1)


def run(seconds):
    for _ in range(int(seconds / 0.05)):
        mcrfpy.step(0.05)


a, b, c = scene("a"), scene("b"), scene("c")
mcrfpy.current_scene = a
mcrfpy.step(0.05)

# An immediate change during a transition wins.
b.activate(mcrfpy.Transition.FADE, 1.0)
run(0.3)
if mcrfpy.current_scene is not a:
    fail("during the fade the current scene is %r, expected the outgoing a" % mcrfpy.current_scene)
mcrfpy.current_scene = c
if mcrfpy.current_scene is not c:
    fail("an immediate change during a fade gave %r" % mcrfpy.current_scene)
run(1.5)
if mcrfpy.current_scene is not c:
    fail("the cancelled fade's target replaced the scene set after it: %r" % mcrfpy.current_scene)

# Unregistering the target of a transition ends it; the outgoing scene stays.
keys = []
c.on_key = lambda key, action: keys.append(key)
b.activate(mcrfpy.Transition.FADE, 1.0)
run(0.3)
b.unregister()
run(1.5)
if mcrfpy.current_scene is not c:
    fail("after its target was unregistered the fade left %r current" % mcrfpy.current_scene)
automation.keyDown("space")     # crashed here: the current scene was a name with no Scene
automation.keyUp("space")
mcrfpy.window.screenshot()        # a draw: the other place the null Scene was reached
if keys != [mcrfpy.Key.SPACE, mcrfpy.Key.SPACE]:
    fail("the current scene did not get the key events: %r" % keys)

# Unregistering the outgoing scene ends it too; a registered scene is current afterwards.
d = scene("d")
d.activate(mcrfpy.Transition.SLIDE_LEFT, 1.0)
run(0.3)
c.unregister()
run(1.5)
current = mcrfpy.current_scene
if current is None or not current.registered:
    fail("after the outgoing scene was unregistered the current scene is %r" % current)
automation.keyDown("space")
automation.keyUp("space")

# A same-named Scene replaces (unregisters) the target of a transition.
a.activate()
d.activate(mcrfpy.Transition.FADE, 1.0)
run(0.3)
d2 = scene("d")
run(1.5)
if mcrfpy.current_scene is not a:
    fail("replacing the target of a fade left %r current" % mcrfpy.current_scene)
automation.keyDown("space")
automation.keyUp("space")

print("PASS")
sys.exit(0)
