"""#730 (native console): the developer console on the engine overlay, from Python's side.

Headless, so the tools start disabled (decision D1) and the test enables them. Input is driven
with automation inside a Timer callback advanced by mcrfpy.step(), so console code runs inside
a frame, as it does in a game. Everything here is observable without the test hooks: __main__,
sys.stdout, scene.on_key / on_text, the scene's focused drawable, mcrfpy.keyboard.

Covers: running lines in __main__ (once, `_`, blocks, errors that do not end the run), the
streams restored, history (Up), the nested-submit refusal (R1), Esc and the hotkey (D4), the
keyboard sink (D3: a focused console swallows every key, F-keys and arrows included, and a
press on the scene -- consumed by it or not -- gives the keyboard back), and
set_dev_console(False/True), and minimizing a focused console releases the keyboard.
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


K = mcrfpy.Key
real_out, real_err = sys.stdout, sys.stderr
keys, texts, focused_keys = [], [], []
scene = mcrfpy.Scene("t730_console")
scene.on_key = lambda k, s: keys.append((k.name, s.name))
scene.on_text = lambda t: texts.append(t)
mcrfpy.current_scene = scene
# A full-window frame that consumes clicks (and a focusable drawable that takes keys).
bg = mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=(0, 0, 0, 255))
bg.on_click = lambda pos, b, a: True
scene.children.append(bg)
box = mcrfpy.Frame(pos=(600, 600), size=(100, 100), fill_color=(40, 40, 40, 255))
box.on_click = lambda pos, b, a: None          # a press does not consume: focus moves, nothing else
box.on_key = lambda k, s: focused_keys.append(k.name)
scene.children.append(box)


def grave():
    automation.keyDown("`")
    automation.keyUp("`")


def tap(name):
    automation.keyDown(name)
    automation.keyUp(name)


def type_line(text):
    automation.typewrite(text + "\n")


check(mcrfpy.window.console_key == K.GRAVE, "the console key is Grave")
grave()
check(keys == [("GRAVE", "PRESSED"), ("GRAVE", "RELEASED")], f"headless default: the tools are off, Grave is the game's: {keys}")
mcrfpy.set_dev_console(True)
del keys[:]
results = {}


def scenario(timer, runtime):
    timer.stop()
    r = results
    # ---- open: focused input line ---------------------------------------------------------
    grave()
    r["open_keys"] = list(keys)
    type_line("x = 6*7")
    r["x"] = getattr(__main__, "x", None)
    __main__.n = 0
    type_line("(n := n + 1, 1/0)")       # raises: the run goes on, the side effect ran once
    r["n"] = __main__.n
    type_line("_v = 5")
    type_line("_v * 2")
    import builtins
    r["underscore"] = getattr(builtins, "_", None)
    # ---- a block ----------------------------------------------------------------------------
    type_line("def f():")
    type_line("    return 5")
    type_line("")
    type_line("y = f()")
    r["y"] = getattr(__main__, "y", None)
    # ---- streams ----------------------------------------------------------------------------
    type_line("print('to the log')")
    type_line("import sys; sys.stderr.write('err\\n')")
    r["streams"] = sys.stdout is real_out and sys.stderr is real_err
    # ---- history: Up re-runs the last line --------------------------------------------------
    __main__.h = 0
    type_line("h += 1")
    tap("up")
    tap("enter")
    r["h"] = __main__.h
    # ---- R1: a line typed by the code the console runs is refused --------------------------
    type_line("from mcrfpy import automation as _A; _A.typewrite('q = 1\\n')")
    r["q"] = hasattr(__main__, "q")
    # ---- D3: the focused console swallows every key -----------------------------------------
    del keys[:], texts[:]
    for k in ("f5", "left", "up", "shiftleft", "a"):
        tap(k)
    r["swallowed"] = (list(keys), list(texts), sorted(k.name for k in mcrfpy.keyboard.pressed))
    # ---- D4: Esc releases the focus; keys reach the game; the hotkey focuses again ----------
    tap("escape")
    r["esc_keys"] = list(keys)
    tap("f5")
    r["after_esc"] = list(keys)
    del keys[:]
    grave()                              # shown, unfocused: focus it (not close)
    tap("f5")
    r["refocused"] = list(keys)
    # ---- a press on the scene (consumed by the scene) defocuses; the press still arrives ----
    clicks = []
    bg.on_click = lambda pos, b, a: clicks.append(a.name) or True
    automation.click((500, 700))
    r["scene_click"] = list(clicks)
    del keys[:]
    tap("f5")
    r["after_scene_click"] = list(keys)
    bg.on_click = lambda pos, b, a: True
    # ---- a press on a focusable scene drawable: the scene's focus, its keys --------------------
    grave()                              # focus the console again
    del focused_keys[:], keys[:]
    automation.click((650, 650))
    tap("right")
    r["box_focus"] = (scene.focused is box, list(focused_keys))
    # ---- minimizing the focused console (right press on its title bar) gives the keyboard back -
    grave()                              # focus the console again
    del keys[:]
    automation.rightClick((200, 6))      # minimize
    tap("f5")
    r["minimized_keys"] = list(keys)
    automation.rightClick((200, 6))      # restore: a press on the console, which focuses it
    del keys[:]
    tap("f5")
    r["restored_keys"] = list(keys)
    tap("escape")                        # shown, unfocused
    # ---- the hotkey on a focused console closes it ------------------------------------------
    grave()                              # focus
    grave()                              # close
    del keys[:]
    tap("f5")
    r["closed"] = list(keys)
    # ---- set_dev_console(False): closed, Grave is the game's; True: the hotkey again ----------
    grave()                              # open
    mcrfpy.set_dev_console(False)
    del keys[:]
    tap("f5")
    grave()
    r["disabled"] = list(keys)
    mcrfpy.set_dev_console(True)
    del keys[:]
    grave()
    tap("f5")
    r["reenabled"] = list(keys)
    grave()                              # close
    r["done"] = True


mcrfpy.Timer("t730_console_go", scenario, 10)
for _ in range(10):
    mcrfpy.step(0.02)
    if results.get("done"):
        break

r = results
check(r.get("done"), f"the scenario ran: {sorted(r)}")
check(r["open_keys"] == [], f"Grave opens the console and is not the game's: {r['open_keys']}")
check(r["x"] == 42, f"x = 6*7 ran in __main__: {r['x']}")
check(r["n"] == 1, f"a raising line ran once, and later lines still run: n == {r['n']}")
check(r["underscore"] == 10, f"_ holds the last value: {r['underscore']}")
check(r["y"] == 5, f"a block (def / indented line / empty line) ran: y == {r['y']}")
check(r["streams"], "sys.stdout / sys.stderr are the originals after every run")
check(r["h"] == 2, f"Up recalls the last line and Enter runs it again: h == {r['h']}")
check(r["q"] is False, "a line the running command typed into the console is refused")
check(r["swallowed"] == ([], [], []),
      f"a focused console swallows F5, arrows, Shift and letters (no on_key, on_text or held key): {r['swallowed']}")
check(r["esc_keys"] == [], f"Esc is the console's (it releases the focus): {r['esc_keys']}")
check(r["after_esc"] == [("F5", "PRESSED"), ("F5", "RELEASED")], f"after Esc, keys reach the game: {r['after_esc']}")
check(r["refocused"] == [], f"the hotkey on a shown, unfocused console focuses it: {r['refocused']}")
check(r["scene_click"] == ["PRESSED", "RELEASED"], f"a press on the scene still reaches it: {r['scene_click']}")
check(r["after_scene_click"] == [("F5", "PRESSED"), ("F5", "RELEASED")],
      f"a press on the scene that the scene consumed gives the keyboard back: {r['after_scene_click']}")
check(r["box_focus"] == (True, ["RIGHT", "RIGHT"]),
      f"a press on a focusable scene drawable focuses it and its keys arrive: {r['box_focus']}")
check(r["minimized_keys"] == [("F5", "PRESSED"), ("F5", "RELEASED")],
      f"minimizing the focused console releases the keyboard: {r['minimized_keys']}")
check(r["restored_keys"] == [], f"restoring it (a press on it) focuses it again: {r['restored_keys']}")
check(r["closed"] == [("F5", "PRESSED"), ("F5", "RELEASED")], f"the hotkey on a focused console closes it: {r['closed']}")
check(r["disabled"] == [("F5", "PRESSED"), ("F5", "RELEASED"), ("GRAVE", "PRESSED"), ("GRAVE", "RELEASED")],
      f"set_dev_console(False) closes the console and frees Grave: {r['disabled']}")
check(r["reenabled"] == [], f"set_dev_console(True): Grave opens (and focuses) it again: {r['reenabled']}")

if errors:
    print(f"FAIL: {len(errors)} check(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
