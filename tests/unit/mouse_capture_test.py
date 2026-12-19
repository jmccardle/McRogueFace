"""#590: mouse capture.

A drawable whose on_click consumed a button press (returned truthy, #730) captures the mouse: until every button it
took is released, it receives every button event (press and release, wherever they are
made) through on_click and every motion through on_move, wherever the pointer is. Other
drawables keep their hover callbacks (on_enter/on_exit/on_move over them); the holder is
not called twice for one motion.
mcrfpy.mouse.capture is that drawable, or None.

Ending a capture whose release the window never got:
  - a new press of a captured button: the capturer first gets that button's release, at the
    last position the engine knew, then the press is dispatched as usual;
  - the window loses focus: the capturer gets the release of every captured button.
"""
import sys

import mcrfpy
from mcrfpy import automation

B = mcrfpy.MouseButton
S = mcrfpy.InputState
errors = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        errors.append(msg)


scene = mcrfpy.Scene("capture")
mcrfpy.current_scene = scene


def recorder(log, name):
    def on_click(pos, button, action):
        log.append((name, "click", (int(pos.x), int(pos.y)), button, action))
        return action == S.PRESSED   # #730: consuming the press is what captures

    def on_move(pos):
        log.append((name, "move", (int(pos.x), int(pos.y))))
    return on_click, on_move


log = []
a = mcrfpy.Frame(pos=(50, 50), size=(100, 100))
b = mcrfpy.Frame(pos=(300, 50), size=(100, 100))
a.on_click, a.on_move = recorder(log, "a")
b.on_click, b.on_move = recorder(log, "b")
scene.children.append(a)
scene.children.append(b)

IN_A, IN_B, NOWHERE = (60, 60), (320, 80), (600, 500)


def take():
    out = list(log)
    log.clear()
    return out


# --- the press captures; motion and release anywhere go to the capturer ---------------------
check(mcrfpy.mouse.capture is None, "no capture before any press")
automation.moveTo(IN_A)
take()
automation.mouseDown(IN_A)
check(take() == [("a", "click", IN_A, B.LEFT, S.PRESSED)], "the press reaches a")
check(mcrfpy.mouse.capture is a, "a holds the capture")
automation.moveTo(NOWHERE)
check(take() == [("a", "move", NOWHERE)], "motion outside a goes to a")
automation.moveTo(IN_B)
check(take() == [("b", "move", IN_B), ("a", "move", IN_B)],
      "motion over b reaches b as hover always does, and a as the capture's holder")
automation.moveTo(IN_A)
check(take() == [("a", "move", IN_A)], "motion back over a reaches a once")
automation.moveTo(IN_B)
take()
automation.mouseUp(IN_B)
check(take() == [("a", "click", IN_B, B.LEFT, S.RELEASED)], "the release over b goes to a, not b")
check(mcrfpy.mouse.capture is None, "the release ends the capture")
automation.moveTo(NOWHERE)
check(take() == [], "after the capture, motion outside a reaches nobody")

# --- a press on nothing captures nothing ------------------------------------------------------
automation.mouseDown(NOWHERE)
check(mcrfpy.mouse.capture is None and take() == [], "a press on no handler captures nothing")
automation.mouseUp(IN_A)
check(take() == [("a", "click", IN_A, B.LEFT, S.RELEASED)], "an uncaptured release goes by position, as before")

# --- other buttons go to the capturer while it holds the capture ------------------------------
automation.mouseDown(IN_A)
automation.mouseDown(IN_B, button="right")
automation.mouseUp(IN_B, button="right")
check(take() == [("a", "click", IN_A, B.LEFT, S.PRESSED),
                 ("a", "click", IN_B, B.RIGHT, S.PRESSED),
                 ("a", "click", IN_B, B.RIGHT, S.RELEASED)], "a second button's press and release go to the capturer")
check(mcrfpy.mouse.capture is a, "the first button still holds the capture")
automation.mouseUp(NOWHERE)
check(take() == [("a", "click", NOWHERE, B.LEFT, S.RELEASED)] and mcrfpy.mouse.capture is None,
      "the last release ends it")

# --- the wheel is not captured ----------------------------------------------------------------
automation.mouseDown(IN_A)
automation.moveTo(IN_B)
take()
b.on_scroll = lambda pos, delta: log.append(("b", "scroll", (int(pos.x), int(pos.y)), (delta.x, delta.y)))
automation.scroll(1, IN_B)
b.on_scroll = None
got = [e for e in take() if e[1] in ("click", "scroll")]
check(got == [("b", "scroll", IN_B, (0.0, 1.0))] and mcrfpy.mouse.capture is a,
      f"the wheel goes by position during a capture, to on_scroll, and leaves the capture ({got})")
automation.mouseUp(IN_A)
take()

# --- a lost release: a new press of the captured button ends the capture first ----------------
automation.moveTo(IN_A)
automation.mouseDown(IN_A)
automation.moveTo((70, 70))
take()
automation.mouseDown(IN_B)            # the left release in between never arrived
check(take() == [("a", "click", (70, 70), B.LEFT, S.RELEASED),
                 ("b", "click", IN_B, B.LEFT, S.PRESSED)],
      "a re-press first releases the old capture at the last known position, then presses afresh")
check(mcrfpy.mouse.capture is b, "and the new press captures")
automation.mouseUp(IN_B)
take()

# --- a lost release: focus loss releases every captured button --------------------------------
automation.moveTo(IN_A)
automation.mouseDown(IN_A)
automation.mouseDown(IN_A, button="middle")
take()
automation.loseFocus()
got = take()
check(sorted(e[3] for e in got) == sorted([B.LEFT, B.MIDDLE]) and
      all(e[:3] == ("a", "click", IN_A) and e[4] == S.RELEASED for e in got),
      f"losing focus releases every captured button at the capturer ({got})")
check(mcrfpy.mouse.capture is None, "and ends the capture")
automation.gainFocus()

# --- a capturer that is removed and dropped mid-capture --------------------------------------
c = mcrfpy.Frame(pos=(50, 200), size=(50, 50))
c_log = []
c.on_click = lambda pos, button, action: c_log.append(action) or action == S.PRESSED
scene.children.append(c)
automation.mouseDown((60, 210))
check(mcrfpy.mouse.capture is c, "c captures")
scene.children.remove(c)
automation.mouseUp((60, 210))
check(c_log == [S.PRESSED, S.RELEASED], "a capturer removed from the scene still gets its release")
automation.mouseDown((60, 210))      # nothing there now
check(mcrfpy.mouse.capture is None, "nothing captured")
c2 = mcrfpy.Frame(pos=(50, 200), size=(50, 50))
c2.on_click = lambda pos, button, action: action == S.PRESSED
scene.children.append(c2)
automation.mouseUp((60, 210))
automation.mouseDown((60, 210))
check(mcrfpy.mouse.capture is c2, "c2 captures")
scene.children.remove(c2)
del c2
automation.mouseUp(IN_A)
check(take() == [], "the release of a capturer that no longer exists goes to nobody")
check(mcrfpy.mouse.capture is None, "and the capture is over")

# --- a Python subclass's on_click method captures too ------------------------------------------
class Knob(mcrfpy.Frame):
    def __init__(self, **kw):
        super().__init__(**kw)
        self.events = []

    def on_click(self, pos, button, action):
        self.events.append(("click", action))
        return action == S.PRESSED

    def on_move(self, pos):
        self.events.append(("move", (int(pos.x), int(pos.y))))


knob = Knob(pos=(200, 300), size=(20, 20))
scene.children.append(knob)
automation.mouseDown((205, 305))
automation.moveTo(NOWHERE)
automation.mouseUp(NOWHERE)
check(knob.events == [("click", S.PRESSED), ("move", NOWHERE), ("click", S.RELEASED)],
      f"a subclass's on_click/on_move methods get the captured events ({knob.events})")

# --- a grid: on_click gets the release anywhere; on_cell_click only over a cell -----------------
grid = mcrfpy.Grid(grid_size=(4, 4), pos=(50, 400), size=(64, 64), texture=mcrfpy.default_texture)
grid_log = []
grid.on_click = lambda pos, button, action: grid_log.append(("click", action)) or action == S.PRESSED
grid.on_cell_click = lambda cell, button, action: grid_log.append(("cell", (int(cell.x), int(cell.y)), action))
scene.children.append(grid)
automation.mouseDown((55, 405))
automation.mouseUp(NOWHERE)
# #730: the cell handler runs first (it returns None, so the view's on_click runs too and
# consumes the press, capturing the mouse for the grid).
check(grid_log == [("cell", (0, 0), S.PRESSED), ("click", S.PRESSED), ("click", S.RELEASED)],
      f"a grid's on_click gets a release outside it, its on_cell_click does not ({grid_log})")
grid_log.clear()
automation.mouseDown((55, 405))
automation.mouseUp((55, 425))
check(grid_log == [("cell", (0, 0), S.PRESSED), ("click", S.PRESSED),
                   ("cell", (0, 1), S.RELEASED), ("click", S.RELEASED)],
      f"over a cell, the release reaches on_cell_click as before ({grid_log})")

# --- mouse.capture is read-only ---------------------------------------------------------------
try:
    mcrfpy.mouse.capture = a
    check(False, "mouse.capture is read-only")
except AttributeError:
    check(True, "mouse.capture is read-only")

if errors:
    print(f"FAIL: {len(errors)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
