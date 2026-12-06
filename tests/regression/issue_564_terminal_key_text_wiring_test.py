"""#564: `scene.on_key = term.key; scene.on_text = term.text` is the complete keyboard wiring
for a TerminalLayer. The layer de-duplicates per keystroke: when key() has encoded a keystroke,
the text event of the same keystroke is not sent again, and AltGr text (Ctrl+Alt on many
layouts) is sent as text. Events are injected the way a backend delivers them: KeyPressed,
the text it typed (TextEntered), KeyReleased.
"""
import sys
import mcrfpy
from mcrfpy import automation

errors = []
K, S = mcrfpy.Key, mcrfpy.InputState


def check(name, ok, detail=""):
    if ok:
        print(f"  PASS: {name}")
    else:
        errors.append(name)
        print(f"  FAIL: {name} {detail}")


tex = mcrfpy.Texture.from_font(mcrfpy.Font("assets/McRogueFaceMono-Regular.ttf"), 16)
out = []
term = mcrfpy.TerminalLayer(texture=tex, grid_size=(20, 4), on_output=out.append)
states = []


def on_key(key, state):
    states.append((key, state))
    term.key(key, state)


scene = mcrfpy.Scene("t564")
scene.on_key = on_key
scene.on_text = term.text
mcrfpy.current_scene = scene


def sent():
    b = b"".join(out)
    out.clear()
    return b


def stroke(key, text=None, mods=()):
    """One keystroke: modifiers down, key down, its text, key up, modifiers up."""
    for m in mods:
        automation.keyDown(m)
    automation.keyDown(key)
    if text is not None:
        automation.typeText(text)
    automation.keyUp(key)
    for m in reversed(mods):
        automation.keyUp(m)


# --- legacy encoding ------------------------------------------------------------------------
stroke("x", "x", ("alt",))
check("Alt+x sends ESC x once", (r := sent()) == b"\x1bx", repr(r))

stroke("c", None, ("ctrl",))
check("Ctrl+c sends ETX", (r := sent()) == b"\x03", repr(r))
stroke("c", "c", ("ctrl",))   # a backend that also reports 'c' as text
check("Ctrl+c with a text event still sends ETX once", (r := sent()) == b"\x03", repr(r))

stroke("a", "A", ("shift",))
check("Shift+a sends the text A", (r := sent()) == b"A", repr(r))

stroke("q", "@", ("ctrl", "alt"))
check("AltGr (Ctrl+Alt) text is sent as text", (r := sent()) == b"@", repr(r))
stroke("q", "Q", ("ctrl", "alt", "shift"))
check("Ctrl+Alt+Shift+q typing its own letter is the key", (r := sent()) == b"\x1b\x11", repr(r))
stroke("q", None, ("ctrl", "alt"))
check("Ctrl+Alt+q with no text is ESC ^Q", (r := sent()) == b"\x1b\x11", repr(r))

stroke("1", "!", ("alt", "shift"))
check("Alt+Shift+1 is ESC and the text it typed", (r := sent()) == b"\x1b!", repr(r))

# A held-back press with no text and no release yet goes out at the end of the frame's input.
automation.keyDown("alt")
automation.keyDown("x")
check("Alt+x held: waits for its text", (r := sent()) == b"", repr(r))
mcrfpy.step(0.01)
check("...sent by the next frame", (r := sent()) == b"\x1bx", repr(r))
automation.keyUp("x")
automation.keyUp("alt")
check("...and the release adds nothing", (r := sent()) == b"", repr(r))

# Dead key / composed text: a key the backend cannot name, then the composed character.
term.key(K.UNKNOWN)
check("Key.UNKNOWN (a dead key) sends nothing and does not raise", (r := sent()) == b"", repr(r))
stroke("e", "é")
check("composed text arrives as text", (r := sent()) == "é".encode(), repr(r))

# Text with no keystroke of key()'s (an input method, typeText) is never dropped.
stroke("c", None, ("ctrl",))
sent()
automation.typeText("zz")
check("text after a finished keystroke is sent", (r := sent()) == b"zz", repr(r))

# Key repeat (#549): every repeat is its own keystroke, each with its own text.
states.clear()
automation.keyDown("ctrl")
automation.keyDown("c")
automation.keyDown("c")
automation.keyDown("c")
automation.keyUp("c")
automation.keyUp("ctrl")
check("repeats are REPEATED", [s for k, s in states if k == K.C] == [S.PRESSED, S.REPEATED, S.REPEATED, S.RELEASED],
      repr(states))
check("Ctrl+c held: one ETX per press and repeat", (r := sent()) == b"\x03" * 3, repr(r))
automation.keyDown("alt")
for _ in range(3):
    automation.keyDown("x")
    automation.typeText("x")
automation.keyUp("x")
automation.keyUp("alt")
check("Alt+x held: ESC x per press and repeat, no extra x", (r := sent()) == b"\x1bx" * 3, repr(r))

# Explicit mods (not the event's): encoded at once, as before.
term.key(K.X, S.PRESSED, "alt")
check("key(X, mods='alt') called directly sends at once", (r := sent()) == b"\x1bx", repr(r))

# --- kitty keyboard protocol: report all keys as escape codes -------------------------------
term.write(b"\x1b[>11u")   # disambiguate | report events | report all keys
stroke("a", "a")
r = sent()
check("report all: a plain letter is a press and a release, no text", r == b"\x1b[97u\x1b[97;1:3u", repr(r))
stroke("a", "A", ("shift",))
r = sent()
check("report all: Shift+a is shift, a, their releases; no text",
      r == b"\x1b[57441;2u\x1b[97;2u\x1b[97;2:3u\x1b[57441;1:3u", repr(r))
term.write(b"\x1b[<u\x1b[>27u")   # + report associated text
stroke("1", "!", ("shift",))
r = sent()
check("report associated text: Shift+1 carries the text it typed (!)", b";33u" in r and b"!" not in r, repr(r))
term.write(b"\x1b[<u")

print("PASS" if not errors else f"FAIL: {errors}")
sys.exit(0 if not errors else 1)
