"""Regression test for #730 (step 7): typed text goes to scene.on_text first, then focus.

Plan section 5: text routes as keys do. scene.on_text (property, else the Scene subclass
method) runs first; a truthy return consumes the text; None or False passes it to the focused
drawable's on_text, then to each ancestor, until one returns something truthy.

One addition (#564 keystroke serial): when scene.on_key consumed a key PRESS (or REPEAT), the
text that keystroke typed still reaches scene.on_text, but not the focus chain. A scene hotkey
such as "i" must not also type "i" into the focused field. Text typed after a key the scene
passed on reaches the focus chain.
"""
import sys
import mcrfpy
from mcrfpy import automation

K, S = mcrfpy.Key, mcrfpy.InputState
failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


log = []


def texter(name, ret=None):
    def on_text(text):
        log.append((name, text))
        return ret
    return on_text


scene = mcrfpy.Scene("t730_text")
scene.activate()


def build(scene_ret=None, field_ret=None, box_ret=None):
    while len(scene.children):
        scene.children.pop()
    log.clear()
    box = mcrfpy.Frame(pos=(0, 0), size=(200, 200))
    field = mcrfpy.Frame(pos=(10, 10), size=(100, 20))
    box.on_text = texter("box", box_ret)
    field.on_text = texter("field", field_ret)
    box.children.append(field)
    scene.children.append(box)
    scene.on_text = texter("scene", scene_ret)
    scene.on_key = None
    field.focus()
    return box, field


def stroke(key, text):
    """KeyPressed, the text it typed, KeyReleased: one keystroke."""
    automation.keyDown(key)
    automation.typeText(text)
    automation.keyUp(key)


# --- the scene first, then the focus chain ---------------------------------------------------
build(scene_ret=True)
automation.typeText("x")
check(log == [("scene", "x")], "a truthy scene.on_text consumes the text: %r" % log)

build(scene_ret=None)
automation.typeText("x")
check(log == [("scene", "x"), ("field", "x"), ("box", "x")],
      "an unconsumed text goes to the focused drawable, then its ancestors: %r" % log)

build(scene_ret=False, field_ret=True)
automation.typeText("y")
check(log == [("scene", "y"), ("field", "y")], "a truthy focused on_text stops the bubble: %r" % log)

build(scene_ret=None)
automation.typeText("\u00e9")
check(("field", "\u00e9") in log, "non-ASCII text reaches the focused drawable: %r" % log)

# --- a keystroke the scene consumed keeps its text from the focus chain ----------------------
box, field = build()
scene.on_key = lambda key, state: key == K.I       # a scene hotkey: "i"
stroke("i", "i")
check(log == [("scene", "i")],
      "the text of a key scene.on_key consumed reaches scene.on_text only: %r" % log)
log.clear()
stroke("j", "j")
check(log == [("scene", "j"), ("field", "j"), ("box", "j")],
      "the text of a key scene.on_key passed reaches the focus chain: %r" % log)
log.clear()
automation.keyDown("i")
automation.keyUp("i")
automation.typeText("k")         # a later keystroke's text: not the hotkey's
check(log == [("scene", "k"), ("field", "k"), ("box", "k")],
      "text after the hotkey's release is not the hotkey's: %r" % log)

# The focus chain consuming the key does not keep the text from it (the field types it).
box, field = build()
field.on_key = lambda key, state: True
stroke("m", "m")
check(log == [("scene", "m"), ("field", "m"), ("box", "m")],
      "a key the focus chain consumed still types its text into the chain: %r" % log)

# --- subclass methods ------------------------------------------------------------------------
class Field(mcrfpy.Frame):
    def on_text(self, text):
        log.append(("Field", text))
        return True


class TextScene(mcrfpy.Scene):
    def on_text(self, text):
        log.append(("TextScene", text))


s2 = TextScene("t730_text_sub")
f2 = Field(pos=(0, 0), size=(10, 10))
s2.children.append(f2)
s2.activate()
f2.focus()
log.clear()
automation.typeText("z")
check(log == [("TextScene", "z"), ("Field", "z")],
      "a Scene subclass on_text that returns None passes to a Field.on_text method: %r" % log)

# --- nothing focused --------------------------------------------------------------------------
scene.activate()
box, field = build()
field.unfocus()
automation.typeText("q")
check(log == [("scene", "q")], "with nothing focused only the scene sees text: %r" % log)

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
