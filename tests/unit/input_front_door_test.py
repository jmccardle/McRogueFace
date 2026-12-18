"""#730 step 1: one front door for input.

Every injected event (key, text, mouse, window) goes through the same entry point a window
event does (GameEngine::routeEvent), and the per-window input state it maintains is what
mcrfpy.keyboard, mcrfpy.mouse and mcrfpy.window report. This pins that state exactly as it
was before the state moved: held keys, PRESSED/REPEATED/RELEASED, modifiers, pointer, capture,
focus, the exit position of a window leave. It also checks that the event being dispatched is
restored after an event injected from inside a handler (observed through a TerminalLayer, the
one consumer of that ambient state, #564).
"""
import sys
import mcrfpy
from mcrfpy import automation

K, S, B = mcrfpy.Key, mcrfpy.InputState, mcrfpy.MouseButton
kb, mouse = mcrfpy.keyboard, mcrfpy.mouse
errors = []


def check(name, ok, detail=""):
    if ok:
        print(f"  PASS: {name}")
    else:
        errors.append(name)
        print(f"  FAIL: {name} {detail}")


scene = mcrfpy.Scene("front_door")
mcrfpy.current_scene = scene
keys = []    # (key, state, keyboard[key], shift) at handler time
texts = []


def on_key(key, state):
    keys.append((key, state, kb[key], kb.shift))


scene.on_key = on_key
scene.on_text = texts.append

# --- keys: held state, repeat, release ---------------------------------------------------
automation.keyDown("a")
check("press: held inside the handler", keys[-1] == (K.A, S.PRESSED, True, False), repr(keys[-1:]))
automation.keyDown("a")
check("second press is REPEATED", keys[-1] == (K.A, S.REPEATED, True, False), repr(keys[-1:]))
automation.keyUp("a")
check("release: cleared inside the handler", keys[-1] == (K.A, S.RELEASED, False, False), repr(keys[-1:]))
check("nothing held after release", kb.pressed == frozenset(), repr(kb.pressed))

# --- modifiers: the modifier's own press counts, its release does not (#497, #511) ---------
automation.keyDown("shift")
check("Shift's own press reports shift", keys[-1] == (K.LEFT_SHIFT, S.PRESSED, True, True), repr(keys[-1:]))
automation.keyDown("b")
check("a key under Shift reports shift", keys[-1] == (K.B, S.PRESSED, True, True), repr(keys[-1:]))
automation.keyUp("b")
automation.keyUp("shift")
check("Shift's own release does not report shift", keys[-1] == (K.LEFT_SHIFT, S.RELEASED, False, False),
      repr(keys[-1:]))
check("keyboard.shift cleared", kb.shift is False)

# --- text: typewrite is press, text, release; typeText is text alone -----------------------
keys.clear()
automation.typewrite("Q")
check("typewrite('Q'): shift, q, text, release, release",
      [(k, s) for k, s, _, _ in keys] == [(K.LEFT_SHIFT, S.PRESSED), (K.Q, S.PRESSED), (K.Q, S.RELEASED),
                                          (K.LEFT_SHIFT, S.RELEASED)] and texts == ["Q"],
      repr((keys, texts)))
check("Q pressed under shift", keys[1][3] is True, repr(keys[1]))
texts.clear()
automation.typeText("é")
check("typeText delivers the code point", texts == ["é"], repr(texts))

# --- focus loss forgets every held key and modifier ----------------------------------------
check("window focused at start", mcrfpy.window.focused is True)
automation.keyDown("shift")
automation.keyDown("c")
check("held before focus loss", kb[K.C] and kb.shift, repr(kb))
automation.loseFocus()
check("window unfocused", mcrfpy.window.focused is False)
check("focus loss clears held keys", kb.pressed == frozenset(), repr(kb.pressed))
check("focus loss clears modifiers", kb.shift is False)
automation.gainFocus()
check("window focused again", mcrfpy.window.focused is True)
keys.clear()
automation.keyDown("c")
check("a key held across focus loss is PRESSED again, not REPEATED",
      keys[-1][:2] == (K.C, S.PRESSED), repr(keys))
# The injected modifiers come from the same held set: Shift's release was lost with the focus.
check("Shift held before focus loss is not reported after it", keys[-1][3] is False, repr(keys))
automation.keyUp("c")

# --- mouse: pointer, clicks, capture, window leave -----------------------------------------
clicks, hovers = [], []
frame = mcrfpy.Frame(pos=(20, 20), size=(100, 100))
frame.on_click = lambda pos, button, action: (clicks.append((pos.x, pos.y, button, action, mouse.capture))
                                              or action == S.PRESSED)   # #730: consuming captures
frame.on_enter = lambda pos: hovers.append(("enter", pos.x, pos.y))
frame.on_exit = lambda pos: hovers.append(("exit", pos.x, pos.y))
scene.children.append(frame)

automation.moveTo((30, 30))
check("moveTo moves the pointer", (mouse.pos.x, mouse.pos.y) == (30, 30), repr(mouse.pos))
check("automation.position follows", tuple(automation.position()) == (30, 30), repr(automation.position()))
check("moving in enters", hovers == [("enter", 30, 30)], repr(hovers))
automation.mouseDown((40, 45))
check("press at its own position", clicks[-1][:4] == (40, 45, B.LEFT, S.PRESSED), repr(clicks[-1:]))
check("the press captures the mouse", clicks[-1][4] is frame, repr(clicks[-1:]))
check("pointer is the press position", (mouse.pos.x, mouse.pos.y) == (40, 45), repr(mouse.pos))
automation.mouseUp((200, 200))
check("captured release elsewhere reaches the holder", clicks[-1][:4] == (200, 200, B.LEFT, S.RELEASED),
      repr(clicks[-1:]))
check("capture ends with the release", mouse.capture is None, repr(mouse.capture))
automation.mouseLeave()
check("window leave exits at the last MOVE position", hovers[-1] == ("exit", 30, 30), repr(hovers))
automation.scroll(1, (50, 60))
check("scroll moves the pointer", (mouse.pos.x, mouse.pos.y) == (50, 60), repr(mouse.pos))

# --- nested injection restores the event being dispatched ----------------------------------
tex = mcrfpy.Texture.from_font(mcrfpy.Font("assets/McRogueFaceMono-Regular.ttf"), 16)
out = []
term = mcrfpy.TerminalLayer(texture=tex, grid_size=(20, 4), on_output=out.append)
nested = []


def sent():
    b = b"".join(out)
    out.clear()
    return b


def term_key(key, state):
    # An event injected from inside the handler runs (and ends) before term.key() reads
    # which event is being dispatched: it must be this key event again.
    if key == K.X and state == S.PRESSED and nested:
        nested.pop(0)()
    term.key(key, state)


def nested_text():
    automation.typeText("q")


def nested_move():
    automation.moveTo((5, 5))


scene.on_key = term_key
scene.on_text = term.text
sent()
for name, inner, expect in (("no nesting", None, b"\x1bx"),
                            ("nested text", nested_text, b"q\x1bx"),
                            ("nested mouse move", nested_move, b"\x1bx")):
    if inner:
        nested.append(inner)
    automation.keyDown("alt")
    automation.keyDown("x")
    automation.typeText("x")     # the text of this keystroke: encoded with it, not sent again
    automation.keyUp("x")
    automation.keyUp("alt")
    check(f"Alt+x after {name}: ESC x once", (r := sent()) == expect, repr(r))

if errors:
    print(f"FAIL: {len(errors)} check(s): {errors}")
    sys.exit(1)
print("PASS")
sys.exit(0)
