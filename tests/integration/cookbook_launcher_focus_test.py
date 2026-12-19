"""#730 (step 7): Esc and F1 stay the launcher's when an entry focuses a drawable.

Keys go to scene.on_key first, then to the scene's focused drawable (and its ancestors) unless
scene.on_key returned something truthy. The launcher's Esc/F1 handler is the entry scene's
on_key (it wraps the entry's own), so it must return True for Esc and F1, or an entry's focused
widget would see them too. This entry focuses a drawable whose on_key and on_text return True
for everything: Esc must still return to the menu, F1 must still hide and show the bar, and the
widget must never see either key. Every other key goes to the entry's own scene.on_key, then
(the wrapper returns the entry's result) to the focused widget.
"""
import os
import sys
import tempfile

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


def key(name):
    automation.keyDown(name)
    automation.keyUp(name)


app = cookbook.main()
steps(2)

ENTRY = """\
import mcrfpy
scene = mcrfpy.Scene('focus730')
field = mcrfpy.Frame(pos=(100, 100), size=(200, 40))
widget_keys = []
widget_text = []
scene_keys = []
field.on_key = lambda key, state: widget_keys.append((key, state)) or True
field.on_text = lambda text: widget_text.append(text) or True
field.on_click = lambda pos, button, state: True
scene.children.append(field)
def on_key(key, state):
    scene_keys.append((key, state))
    # the entry's own hotkey: its press is consumed, its release is not
    return key == mcrfpy.Key.S and state == mcrfpy.InputState.PRESSED
scene.on_key = on_key
mcrfpy.current_scene = scene
field.focus()
"""

with tempfile.TemporaryDirectory() as tmp:
    path = os.path.join(tmp, "focus730.py")
    with open(path, "w") as f:
        f.write(ENTRY)
    entry = cookbook.Entry("recipe", "Test", "Focus730", "focus730", path=path)
    check(app.launch(entry), "the entry started: %s" % app.last_error)
    steps(3)
    ns = app.session.namespace
    scene, field = ns["scene"], ns["field"]
    check(mcrfpy.current_scene is scene, "the entry's scene is current")
    check(scene.focused is field, "the entry's widget is focused")

    # F1 hides and shows the bar; the widget never sees it.
    check(app.bar.visible, "the bar is shown")
    key("f1")
    check(not app.bar.visible, "F1 hid the bar while a widget is focused")
    key("f1")
    check(app.bar.visible, "F1 showed the bar again")
    K = mcrfpy.Key
    check(all(k != K.F1 for k, _ in ns["widget_keys"]), "the focused widget never saw F1: %r"
          % ns["widget_keys"])
    check(all(k != K.F1 for k, _ in ns["scene_keys"]), "nor did the entry's scene.on_key")

    # Other keys: the entry's scene.on_key, then the widget unless the entry consumed it.
    key("a")
    check([k for k, _ in ns["scene_keys"]] == [K.A, K.A], "the entry's on_key saw A twice")
    check([k for k, _ in ns["widget_keys"]] == [K.A, K.A],
          "the wrapper passed the entry's None on: the widget saw A")
    automation.typeText("a")
    check(ns["widget_text"] == ["a"], "typed text reaches the focused widget")
    key("s")
    check([k for k, _ in ns["widget_keys"]].count(K.S) == 1,
          "the entry's truthy return is the wrapper's: S reached the widget on release only: %r" % ns["widget_keys"])

    # Esc returns to the menu; the widget never sees it.
    widget_keys = ns["widget_keys"]
    key("escape")
    steps(2)
    check(app.running is None and mcrfpy.current_scene is app.menu, "Esc returned to the menu")
    check(all(k != K.ESCAPE for k, _ in widget_keys), "the focused widget never saw Esc: %r"
          % widget_keys)

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
