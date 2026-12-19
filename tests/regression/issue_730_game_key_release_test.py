"""#730 (native console): a key whose PRESSED the game saw delivers its RELEASED to the game.

Half a key is never anyone's: only keys whose press the engine overlay took have their release
swallowed. A key the game holds while a developer tool takes the keyboard: its auto-repeats are
the tool's (D3: a focused tool consumes every key event) but do not make the key the overlay's,
so its release reaches the game, after Esc or while the tool is still focused.

Headless with the tools enabled; scene.on_key observes what the game gets.
"""
import sys

import mcrfpy
from mcrfpy import automation

errors = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


keys = []
scene = mcrfpy.Scene("t730_game_release")
scene.on_key = lambda k, s: keys.append((k.name, s.name))
mcrfpy.current_scene = scene
mcrfpy.set_dev_console(True)
r = {}


def tap(name):
    automation.keyDown(name)
    automation.keyUp(name)


def go(timer, runtime):
    timer.stop()
    # 1. hold D, the console takes the keyboard, D repeats, Esc, release D
    automation.keyDown("d")                         # the game's PRESSED
    tap("`")                                        # opens the console, focused
    automation.keyDown("d")                         # auto-repeat: the console's (D3)
    automation.keyDown("d")
    r["repeats"] = list(keys)
    tap("escape")                                   # the console lets the keyboard go
    automation.keyUp("d")
    r["after_esc"] = list(keys)
    # 2. the same, released while the console is still focused
    del keys[:]
    automation.keyDown("d")
    tap("`")                                        # focuses the (shown) console
    automation.keyDown("d")
    automation.keyUp("d")
    r["while_focused"] = list(keys)
    # 3. a key pressed while the console is focused is the console's, release included
    del keys[:]
    automation.keyDown("w")
    tap("escape")
    automation.keyUp("w")
    r["console_key"] = list(keys)
    r["held"] = sorted(k.name for k in mcrfpy.keyboard.pressed)
    tap("`")                                        # focus
    tap("`")                                        # close
    r["done"] = True


mcrfpy.Timer("go", go, 10)
for _ in range(10):
    mcrfpy.step(0.02)
    if r.get("done"):
        break

check(r.get("done"), "the scenario ran")
check(r["repeats"] == [("D", "PRESSED")], f"the repeats of a game key while the console is focused are the console's: {r['repeats']}")
check(r["after_esc"] == [("D", "PRESSED"), ("D", "RELEASED")],
      f"the game key's release reaches the game after Esc: {r['after_esc']}")
check(r["while_focused"] == [("D", "PRESSED"), ("D", "RELEASED")],
      f"and while the console is still focused: {r['while_focused']}")
check(r["console_key"] == [], f"a key pressed into the console is the console's, release included: {r['console_key']}")
check(r["held"] == [], f"nothing is left held: {r['held']}")

if errors:
    print(f"FAIL: {len(errors)} check(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
