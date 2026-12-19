"""Regression test for #730 (step 7): a TerminalLayer's keyboard through a focused drawable.

Plan section 5: a TerminalLayer is not a drawable and takes no focus; the grid that shows it
does. `grid.on_key = term.key; grid.on_text = term.text; grid.focus()` is the complete keyboard
wiring, with the same per-keystroke de-duplication (#564) as the scene wiring: the focus chain
runs inside the event being dispatched, so term.key/term.text see its keystroke serial.

A click on a drawable that takes no keys clears the focus: keys then stop reaching the
terminal (review N7). The grid needs an on_click to be focused by clicking (decision Q5).
term.key / term.text return None, so keys and text keep bubbling to the grid's ancestors.
"""
import sys
import mcrfpy
from mcrfpy import automation

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


tex = mcrfpy.Texture.from_font(mcrfpy.Font("assets/McRogueFaceMono-Regular.ttf"), 16)
out = []
term = mcrfpy.TerminalLayer(texture=tex, grid_size=(20, 4), on_output=out.append)
grid = mcrfpy.Grid(grid_size=(20, 4), pos=(0, 0), size=(320, 64), texture=tex, layers=[term])
grid.on_key = term.key
grid.on_text = term.text
grid.on_click = lambda pos, button, state: True
panel = mcrfpy.Frame(pos=(0, 0), size=(400, 200))
seen = []
panel.on_key = lambda key, state: seen.append(key)
panel.children.append(grid)
button = mcrfpy.Frame(pos=(0, 300), size=(50, 50))
button.on_click = lambda pos, button, state: True

scene = mcrfpy.Scene("t730_focus_term")
scene.children.append(panel)
scene.children.append(button)
scene.activate()


def sent():
    b = b"".join(out)
    out.clear()
    return b


def stroke(key, text=None, mods=()):
    for m in mods:
        automation.keyDown(m)
    automation.keyDown(key)
    if text is not None:
        automation.typeText(text)
    automation.keyUp(key)
    for m in reversed(mods):
        automation.keyUp(m)


grid.focus()
stroke("a", "a")
check(sent() == b"a", "typed text reaches the focused terminal")
stroke("x", "x", ("alt",))
check((r := sent()) == b"\x1bx", "Alt+x is encoded once (#564 serial on the focus chain): %r" % r)
stroke("c", "c", ("ctrl",))
check((r := sent()) == b"\x03", "Ctrl+c with a text event sends ETX once: %r" % r)
stroke("enter")
check((r := sent()) == b"\r", "Enter reaches the terminal: %r" % r)
check(mcrfpy.Key.ENTER in seen, "term.key returns None: the key bubbles on to the panel")

# A scene hotkey consumes its key, and its text never reaches the terminal.
scene.on_key = lambda key, state: key == mcrfpy.Key.Q
stroke("q", "q")
check((r := sent()) == b"", "a key the scene consumed, and its text, do not reach the terminal: %r" % r)
scene.on_key = None

# Clicking a button that takes no keys clears the focus; clicking the grid focuses it again.
automation.mouseDown((20, 320))
automation.mouseUp((20, 320))
check(scene.focused is None, "clicking a button that takes no keys clears the focus")
stroke("b", "b")
check((r := sent()) == b"", "keys stop reaching the terminal: %r" % r)
automation.mouseDown((20, 20))
automation.mouseUp((20, 20))
check(scene.focused is grid, "clicking the grid (it has on_click) focuses it")
stroke("b", "b")
check((r := sent()) == b"b", "keys reach the terminal again: %r" % r)

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
