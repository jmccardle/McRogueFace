"""#730 (native console): the scene explorer on the engine overlay, from Python's side.

Headless with set_dev_console(True); keyboard only (the tree has the focus when the explorer
opens), driven inside a Timer callback. The rows, with the scenes expanded on first open:
  a730, Frame "f1", b730 (current), Frame "bg".
Covers: F4 opens it focused (and is not the game's); Down/Up move the selection, Space toggles
a drawable's visible, Enter on a scene row makes it current at once, Enter on a drawable row
binds it in __main__ as _x (D7); a focused explorer swallows keys (D3); Esc releases the focus;
F4 on a focused explorer hides it, on a shown unfocused one focuses it.
"""
import sys

import __main__
import mcrfpy
from mcrfpy import automation

errors = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


def tap(name):
    automation.keyDown(name)
    automation.keyUp(name)


keys = []
a = mcrfpy.Scene("a730")
b = mcrfpy.Scene("b730")
for s in (a, b):
    s.on_key = lambda k, st: keys.append(k.name)
f1 = mcrfpy.Frame(pos=(10, 10), size=(50, 50), name="f1")
a.children.append(f1)
bg = mcrfpy.Frame(pos=(0, 0), size=(100, 100), name="bg")
b.children.append(bg)
mcrfpy.current_scene = b
mcrfpy.set_dev_console(True)
check(mcrfpy.window.explorer_key == mcrfpy.Key.F4, "the explorer key is F4")
timers_before = len(mcrfpy.timers)
r = {}


def scenario(timer, runtime):
    timer.stop()
    tap("f4")
    r["open_keys"] = list(keys)
    tap("down")                     # a730
    tap("down")                     # Frame "f1"
    tap("space")
    r["hidden"] = f1.visible
    tap("space")
    r["shown"] = f1.visible
    tap("up")                       # a730
    tap("enter")
    r["scene"] = mcrfpy.current_scene.name
    tap("down")                     # Frame "f1"
    tap("enter")
    r["bound"] = getattr(__main__, "_x", None) is f1
    del keys[:]
    for k in ("w", "a", "f5", "left"):
        tap(k)
    r["swallowed"] = list(keys)
    tap("escape")
    tap("f5")
    r["after_esc"] = list(keys)
    del keys[:]
    tap("f4")                       # shown, unfocused: focus
    tap("f5")
    r["refocused"] = list(keys)
    tap("f4")                       # focused: hide
    tap("f5")
    r["hidden_keys"] = list(keys)
    r["done"] = True


mcrfpy.Timer("t730_explorer", scenario, 10)
for _ in range(10):
    mcrfpy.step(0.02)
    if r.get("done"):
        break

check(r.get("done"), "the scenario ran")
check(r["open_keys"] == [], f"F4 opens the explorer and is not the game's: {r['open_keys']}")
check(r["hidden"] is False and r["shown"] is True, f"Space toggles the selected drawable's visible: {r['hidden']} {r['shown']}")
check(r["scene"] == "a730", f"Enter on a scene row makes it current: {r['scene']}")
check(r["bound"], "Enter on a drawable row binds it in __main__ as _x")
check(r["swallowed"] == [], f"a focused explorer swallows W, A, F5, Left: {r['swallowed']}")
check(r["after_esc"] == ["F5", "F5"], f"Esc releases the focus; keys reach the game: {r['after_esc']}")
check(r["refocused"] == [], f"F4 on a shown, unfocused explorer focuses it: {r['refocused']}")
check(r["hidden_keys"] == ["F5", "F5"], f"F4 on a focused explorer hides it: {r['hidden_keys']}")
check(len(mcrfpy.timers) == timers_before, "the explorer made no Timer")

if errors:
    print(f"FAIL: {len(errors)} check(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
