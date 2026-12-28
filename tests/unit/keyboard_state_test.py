"""#613: mcrfpy.keyboard[key] / mcrfpy.keyboard.pressed -- is a key held right now?

State comes from the engine's key event stream (PRESSED sets, RELEASED clears,
REPEATED changes nothing), so automation.keyDown/keyUp drive it exactly like a keyboard.
"""
import sys
import mcrfpy
from mcrfpy import automation

K = mcrfpy.Key
kb = mcrfpy.keyboard

scene = mcrfpy.Scene("kbstate")
mcrfpy.current_scene = scene
seen = []   # (key, action, keyboard[key] at handler time)


def on_key(key, action):
    seen.append((key, action, kb[key]))


scene.on_key = on_key


def check(cond, msg):
    if not cond:
        print("FAIL:", msg)
        sys.exit(1)


check(kb[K.A] is False and kb["A"] is False, "nothing held at start")
check(kb.pressed == frozenset() and isinstance(kb.pressed, frozenset), "pressed empty at start")

# down -> True, with the state already updated inside on_key
automation.keyDown("a")
check(kb[K.A] is True, "A held after keyDown")
check(seen and seen[-1] == (K.A, mcrfpy.InputState.PRESSED, True), f"handler saw new state: {seen}")

# enum and string forms agree
check(kb["A"] is True and kb[K.A] is True and kb[K.A.value] is True, "enum/str/int agree")
check(kb[K.B] is False and kb["B"] is False, "unheld key is False")

# REPEATED keeps it True
automation.keyDown("a")
check(seen[-1][1] == mcrfpy.InputState.REPEATED, f"second down is REPEATED: {seen[-1]}")
check(kb[K.A] is True and seen[-1][2] is True, "A still held after REPEATED")

# two at once
automation.keyDown("b")
check(kb[K.A] and kb[K.B], "A and B held together")
check(kb.pressed == frozenset({K.A, K.B}), f"pressed contents: {kb.pressed}")
check(all(isinstance(k, K) for k in kb.pressed), "pressed holds Key members")

# persists across a scene change
other = mcrfpy.Scene("kbstate_other")
mcrfpy.current_scene = other
check(kb[K.A] and kb[K.B], "held keys survive a scene change")
mcrfpy.current_scene = scene

# release: state already cleared inside on_key
automation.keyUp("a")
check(kb[K.A] is False and kb[K.B] is True, "A released, B still held")
check(seen[-1] == (K.A, mcrfpy.InputState.RELEASED, False), f"handler saw cleared state: {seen[-1]}")
check(kb.pressed == frozenset({K.B}), "pressed after releasing A")

# focus loss clears everything, delivering the RELEASED of each held key first (#815), with the
# state already cleared inside on_key as a real release has it
n = len(seen)
automation.loseFocus()
check(kb[K.B] is False and kb.pressed == frozenset(), "focus loss clears held keys")
check(seen[n:] == [(K.B, mcrfpy.InputState.RELEASED, False)],
      f"#815: focus loss delivers B's RELEASED, state cleared: {seen[n:]}")
automation.gainFocus()

# bad names / values raise what Key conversion raises
for bad, exc in (("NOT_A_KEY", ValueError), (9999, ValueError), (1.5, TypeError), (None, TypeError)):
    try:
        kb[bad]
    except exc:
        pass
    else:
        check(False, f"keyboard[{bad!r}] should raise {exc.__name__}")
try:
    kb[K.UNKNOWN]
except ValueError:
    pass
else:
    check(False, "keyboard[Key.UNKNOWN] should raise ValueError")

# read-only
for target in (lambda: kb.__setitem__(K.A, True), lambda: setattr(kb, "pressed", frozenset())):
    try:
        target()
    except (TypeError, AttributeError):
        pass
    else:
        check(False, "keyboard must be read-only")
try:
    kb[K.A] = True
except TypeError:
    pass
else:
    check(False, "keyboard[k] = x should raise TypeError")

print("PASS")
sys.exit(0)
