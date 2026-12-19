"""#730 (native console): holding a dev-tool hotkey past auto-repeat types nothing.

A keystroke is KeyPressed, the text it typed, KeyReleased (#508); an auto-repeat is another
KeyPressed (REPEATED, #549) with its own text. The hotkey's text was dropped only for the first
press, so a held Grave typed "`" into the console's input line (opening) or into scene.on_text
(closing). Every repeat of a dev-tool hotkey drops its text too.

Headless with the tools enabled; the input line is read through _mcrf_testhooks.
"""
import sys

import _mcrf_testhooks as hooks
import mcrfpy
from mcrfpy import automation

errors = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


texts = []
scene = mcrfpy.Scene("t730_hotkey_repeat")
scene.on_text = lambda t: texts.append(t)
mcrfpy.current_scene = scene
mcrfpy.set_dev_console(True)
r = {}


def hold_grave(repeats):
    """Press, its text, then `repeats` auto-repeats each with its text, then release."""
    automation.keyDown("`")
    automation.typeText("`")
    for _ in range(repeats):
        automation.keyDown("`")
        automation.typeText("`")
    automation.keyUp("`")


def go(timer, runtime):
    timer.stop()
    hold_grave(3)                                   # opens (focused)
    c = hooks.console_state()["console"]
    r["open"] = (c["visible"], c["focused"], c["input"], list(texts))
    hold_grave(3)                                   # closes
    r["closed"] = (hooks.console_state()["console"]["visible"], list(texts))
    automation.typeText("x")                        # later text is the game's again
    r["after"] = list(texts)
    r["done"] = True


mcrfpy.Timer("go", go, 10)
for _ in range(10):
    mcrfpy.step(0.02)
    if r.get("done"):
        break

check(r.get("done"), "the scenario ran")
check(r["open"] == (True, True, "", []), f"held while opening: the console's input stays empty: {r['open']}")
check(r["closed"] == (False, []), f"held while closing: scene.on_text gets nothing: {r['closed']}")
check(r["after"] == ["x"], f"text after the hotkey keystroke still reaches the game: {r['after']}")

if errors:
    print(f"FAIL: {len(errors)} check(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
