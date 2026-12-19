"""#730 (native console): the developer console survives the cookbook launcher.

The launcher, between entries, stops every Timer and animation an entry left, unregisters its
scenes and restores EngineState (mcrfpy.theme among them). None of that may reach the console:
it lives on the engine overlay and owns no Timer, animation, scene or Python object. So, with
the console open and focused: launch an entry that makes timers, an animation and scenes and
changes mcrfpy.theme, go back to the menu, and the console is still open and focused (a line
typed runs, in __main__), and a click on it still stays in the console (the next line typed
still runs there, so the click did not reach the menu and clear the focus).
"""
import os
import sys
import tempfile

import __main__
import mcrfpy
from mcrfpy import automation

from cookbook import launcher as cookbook

failures = []


def check(ok, message):
    print(("ok: " if ok else "FAIL: ") + message)
    if not ok:
        failures.append(message)
    return ok


def steps(n):
    for _ in range(n):
        mcrfpy.step(0.016)


app = cookbook.main()
steps(2)
mcrfpy.set_dev_console(True)
r = {}

ENTRY = """\
import mcrfpy
scene = mcrfpy.Scene('busy730')
other = mcrfpy.Scene('busy730_b')
box = mcrfpy.Frame(pos=(100, 100), size=(50, 50))
scene.children.append(box)
ticks = []
t1 = mcrfpy.Timer('busy730_t1', lambda t, rt: ticks.append(rt), 20)
t2 = mcrfpy.Timer('busy730_t2', lambda t, rt: None, 50)
box.animate('x', 600.0, 5.0)
mcrfpy.theme.font_size = 24
mcrfpy.current_scene = scene
"""


def open_console(timer, runtime):
    timer.stop()
    automation.keyDown("`")
    automation.keyUp("`")
    automation.typewrite("before730 = 1\n")
    r["opened"] = True


mcrfpy.Timer("t730_launcher_open", open_console, 10)
for _ in range(5):
    steps(1)
    if r.get("opened"):
        break
check(getattr(__main__, "before730", None) == 1, "the console is open and runs a line in __main__")

with tempfile.TemporaryDirectory(dir=os.getcwd()) as tmp:
    path = os.path.join(tmp, "busy730.py")
    with open(path, "w") as f:
        f.write(ENTRY)
    theme_size = mcrfpy.theme.font_size
    entry = cookbook.Entry("recipe", "Test", "Busy730", "busy730", path=path)
    check(app.launch(entry), "the entry started: %s" % app.last_error)
    steps(5)
    check(mcrfpy.theme.font_size == 24, "the entry changed the theme")

    def keys_in_entry(timer, runtime):
        timer.stop()
        bar = app.bar.visible
        automation.keyDown("escape"); automation.keyUp("escape")   # the console's: releases its focus
        r["esc_running"] = app.running is not None
        automation.keyDown("f1"); automation.keyUp("f1")           # now the launcher's
        r["f1_bar"] = (bar, app.bar.visible)
        automation.keyDown("f1"); automation.keyUp("f1")
        automation.keyDown("`"); automation.keyUp("`")             # focus the console again
        automation.keyDown("f1"); automation.keyUp("f1")           # the console's
        r["f1_focused"] = app.bar.visible
        r["keys"] = True

    mcrfpy.Timer("t730_launcher_keys", keys_in_entry, 10)
    for _ in range(5):
        steps(1)
        if r.get("keys"):
            break
    check(r.get("esc_running"), "Esc with the console focused is the console's: the entry keeps running")
    check(r.get("f1_bar") == (True, False), "with the console unfocused, F1 is the launcher's: %r" % (r.get("f1_bar"),))
    check(r.get("f1_focused") is True, "with the console focused, F1 is the console's: the bar stays")
    app.back()
    steps(3)
    check(app.running is None and mcrfpy.current_scene is app.menu, "back() returned to the menu")
    check(mcrfpy.theme.font_size == theme_size, "and restored the theme")

    def after_back(timer, runtime):
        timer.stop()
        automation.typewrite("z = 1\n")
        res = mcrfpy.window.resolution
        automation.click((int(res[0]) // 2, 40))     # on the console (its top 40% of the window)
        automation.typewrite("zz = 2\n")
        r["typed"] = True

    mcrfpy.Timer("t730_launcher_after", after_back, 10)
    for _ in range(5):
        steps(1)
        if r.get("typed"):
            break
    check(getattr(__main__, "z", None) == 1, "after back() the console is still open and focused: z = 1 ran")
    check(getattr(__main__, "zz", None) == 2, "a click on the console stays in it: the next line ran too")
    check(mcrfpy.current_scene is app.menu, "the click did not reach the menu's entries")

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
