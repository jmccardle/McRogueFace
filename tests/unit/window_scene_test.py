"""mcrfpy.Window as the engine's window object (#731 B6).

- Window.scene is the scene the window shows; mcrfpy.current_scene is exactly
  mcrfpy.window.scene (one getter, one setter): each sees what the other set, by Scene or by
  name, and Scene.activate() shows the scene in the main window.
- Window() raises RuntimeError naming #732 (a second window is Milestone C); Window.get() and
  mcrfpy.window are the main window, one identity-cached wrapper (a weak reference to it stays
  alive while the engine has the window).
"""
import gc
import sys
import weakref

import mcrfpy

failures = []


def check(cond, what):
    if not cond:
        failures.append(what)
        print("FAIL:", what)


def raises(exc, fn, what, needle=None):
    try:
        fn()
    except exc as e:
        if needle is not None and needle not in str(e):
            failures.append("%s: message %r lacks %r" % (what, str(e), needle))
            print("FAIL:", failures[-1])
        return
    except Exception as e:
        failures.append("%s: raised %s, not %s" % (what, type(e).__name__, exc.__name__))
        print("FAIL:", failures[-1])
        return
    failures.append("%s: did not raise" % what)
    print("FAIL:", failures[-1])


win = mcrfpy.window

# The type and its one instance
check(type(win) is mcrfpy.Window, "mcrfpy.window is a Window")
check(mcrfpy.Window.get() is win, "Window.get() is mcrfpy.window")
raises(RuntimeError, lambda: mcrfpy.Window(), "Window()", "#732")
raises(RuntimeError, lambda: mcrfpy.Window(1, title="x"), "Window(args)", "#732")
ref = weakref.ref(win)
del win
gc.collect()
check(ref() is mcrfpy.window, "the wrapper survives while the engine has the window")
win = mcrfpy.window

# Before any Python scene is shown: the bootstrap scene, not one of Python's
check(win.scene is None, "window.scene is None before a Scene is shown")
check(mcrfpy.current_scene is None, "current_scene is None before a Scene is shown")

a = mcrfpy.Scene("b6_a")
b = mcrfpy.Scene("b6_b")
c = mcrfpy.Scene("b6_c")

win.scene = a
check(win.scene is a, "window.scene = Scene")
check(mcrfpy.current_scene is a, "current_scene sees window.scene")
check(a.active and not b.active, "Scene.active follows window.scene")

mcrfpy.current_scene = b
check(win.scene is b, "window.scene sees current_scene")

win.scene = "b6_a"
check(mcrfpy.current_scene is a, "window.scene = name")

c.activate()
check(win.scene is c and mcrfpy.current_scene is c, "Scene.activate() shows it in the main window")

# Errors: the same from both spellings
raises(TypeError, lambda: setattr(win, "scene", 3), "window.scene = 3", "not int")
raises(TypeError, lambda: setattr(mcrfpy, "current_scene", 3), "current_scene = 3", "not int")
raises(KeyError, lambda: setattr(win, "scene", "b6_missing"), "window.scene = unknown name")
raises(KeyError, lambda: setattr(mcrfpy, "current_scene", "b6_missing"), "current_scene = unknown name")
raises(AttributeError, lambda: delattr(win, "scene"), "del window.scene")
raises(AttributeError, lambda: delattr(mcrfpy, "current_scene"), "del current_scene")
check(win.scene is c, "a failed assignment changes nothing")

# on_enter / on_exit run once per switch, whichever spelling switched
log = []


class Logged(mcrfpy.Scene):
    def on_enter(self):
        log.append(("enter", self.name))

    def on_exit(self):
        log.append(("exit", self.name))


d = Logged("b6_d")
e = Logged("b6_e")
win.scene = d
mcrfpy.current_scene = e
win.scene = d
check(log == [("enter", "b6_d"), ("exit", "b6_d"), ("enter", "b6_e"), ("exit", "b6_e"),
              ("enter", "b6_d")], "lifecycle callbacks: %r" % log)

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
