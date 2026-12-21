"""#731 B3: typed text from a real X keyboard, and the keys that type control characters.

SFML on X11 reports Backspace, Tab, Enter and Escape as text as well as keys (TextEntered 8,
9, 13, 27; Delete as 127); SDL3 sends no text for them. Nothing in the engine reads those code
points: GameEngine::dispatchText drops every control character (#495) before scene.on_text or
any drawable sees it. This pins what a game sees, on both backends: each of those keys reaches
on_key (PRESSED, RELEASED) and none of them reaches on_text, while the printable keys around
them type their text, shifted text included. (The difference itself, below the engine, is
ledgered in tests/LEDGER-731.md, B3.)

Real input (XTEST on a private Xvfb), handled before the child's first frame, so no drawing is
needed (_x11_input.py). SKIPs without xdotool or Xvfb.
"""
import _x11_input as x

x.need_tools()

CHILD = r'''
sc = mcrfpy.Scene("text"); mcrfpy.current_scene = sc
def on_key(key, action):
    log("KEY", key.name, action.name)
    if key == mcrfpy.Key.F12 and action == mcrfpy.InputState.RELEASED:
        done()
def on_text(text):
    log("TEXT", " ".join("U+%04X" % ord(c) for c in text))
sc.on_key = on_key
sc.on_text = on_text
for step in (("key", "a"), ("key", "BackSpace"), ("key", "Tab"), ("key", "Return"),
             ("key", "Escape"), ("key", "KP_Enter"), ("key", "Delete"),
             ("keydown", "Shift_L"), ("key", "b"), ("keyup", "Shift_L"), ("key", "F12")):
    xdo(step[0], "--delay", "0", step[1])
handlers_run_next()
'''

with x.Display() as d:
    rc, lines, err = d.run_child(CHILD)

check = x.Checks()
x.report_child(check, rc, lines, err)
got = x.events(lines)

P, R = "PRESSED", "RELEASED"
expected = [
    ("KEY", "A", P), ("TEXT", "U+0061"), ("KEY", "A", R),
    ("KEY", "BACKSPACE", P), ("KEY", "BACKSPACE", R),
    ("KEY", "TAB", P), ("KEY", "TAB", R),
    ("KEY", "ENTER", P), ("KEY", "ENTER", R),
    ("KEY", "ESCAPE", P), ("KEY", "ESCAPE", R),
    ("KEY", "ENTER", P), ("KEY", "ENTER", R),          # KP_Enter
    ("KEY", "DELETE", P), ("KEY", "DELETE", R),
    ("KEY", "LEFT_SHIFT", P), ("KEY", "B", P), ("TEXT", "U+0042"), ("KEY", "B", R),
    ("KEY", "LEFT_SHIFT", R),
    ("KEY", "F12", P), ("KEY", "F12", R),
]
check(len(got) == len(expected), "%d events (got %d)" % (len(expected), len(got)))
for n, want in enumerate(expected):
    have = got[n] if n < len(got) else None
    check(have == want, "event %d: %s (got %s)" % (n, " ".join(want),
                                                   " ".join(have) if have else None))
texts = [e for e in got if e[0] == "TEXT"]
check(texts == [("TEXT", "U+0061"), ("TEXT", "U+0042")],
      "on_text saw only the printable keys' text: %r" % (texts,))
check.finish()
