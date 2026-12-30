"""#725: mcrfpy.transition (exactly mcrfpy.window.transition) is the scene transition in progress."""
import gc
import sys

import mcrfpy

failures = []


def check(ok, message):
    print(("  ok: " if ok else "FAIL: ") + message)
    if not ok:
        failures.append(message)


class Level(mcrfpy.Scene):
    entered = None

    def on_enter(self):
        self.entered = mcrfpy.transition


def near(a, b):
    return abs(a - b) < 1e-5


a, b = Level("a"), Level("b")
check(mcrfpy.transition is None and mcrfpy.window.transition is None, "None before any scene")
mcrfpy.current_scene = a
check(mcrfpy.transition is None, "None after an immediate change")

b.activate(mcrfpy.Transition.FADE, 1.0)
t = mcrfpy.transition
check(type(t) is mcrfpy.SceneTransition, "a SceneTransition while one runs: %r" % (t,))
check(t.target is b and mcrfpy.current_scene is a, "its target is the Scene object; current_scene is still the old one")
check(t.duration == 1.0 and t.elapsed == 0.0, "duration and elapsed at the start")
mcrfpy.step(0.25)
check(near(mcrfpy.transition.elapsed, 0.25) and near(mcrfpy.window.transition.elapsed, 0.25),
      "elapsed is simulation time: %r" % mcrfpy.transition.elapsed)
check(t.elapsed == 0.0, "an object read earlier does not change")
mcrfpy.step(0.8)
check(mcrfpy.transition is None and mcrfpy.current_scene is b, "None once it ended, in the target")
check(b.entered is None, "and already None in the target's on_enter")
check(t.target is b, "the old object is still readable")

a.activate(mcrfpy.Transition.SLIDE_LEFT, 5.0)
mcrfpy.step(0.1)
b.activate(mcrfpy.Transition.NONE)
check(mcrfpy.transition is None, "an immediate change ends the transition in progress")
a.activate(mcrfpy.Transition.FADE, 5.0)
c = Level("c")
c.activate(mcrfpy.Transition.FADE, 2.0)
check(mcrfpy.transition.target is c and mcrfpy.transition.duration == 2.0, "a second one replaces the first")
c.unregister()
check(mcrfpy.transition is None, "unregistering the target cancels it")

mcrfpy.default_transition, mcrfpy.default_transition_duration = mcrfpy.Transition.FADE, 0.5
mcrfpy.current_scene = a
check(mcrfpy.transition.target is a and mcrfpy.transition.duration == 0.5, "the default transition too")

for what, bad, error in (("mcrfpy.transition", lambda: setattr(mcrfpy, "transition", None), AttributeError),
                         ("target", lambda: setattr(mcrfpy.transition, "target", b), AttributeError),
                         ("SceneTransition()", lambda: mcrfpy.SceneTransition(), TypeError)):
    try:
        bad()
        check(False, "%s should raise" % what)
    except error:
        check(True, "%s raises %s" % (what, error.__name__))

# A transition kept on its own target is a cycle through the scene, which the GC must see.
class Mark:
    pass


import weakref  # noqa: E402
scene = Level("cycle")
scene.activate(mcrfpy.Transition.FADE, 1.0)
scene.mark, scene.how = Mark(), mcrfpy.transition
mark = weakref.ref(scene.mark)
scene.unregister()
del scene
gc.collect()
check(mark() is None, "a scene that holds the transition to it is collected")

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
