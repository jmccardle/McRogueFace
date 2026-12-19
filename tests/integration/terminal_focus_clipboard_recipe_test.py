"""#591, #592: the docs/terminal.md recipes that wire a TerminalLayer to the window's focus and
to the clipboard, run as written there.

  focus:  window.on_focus / on_unfocus call term.focus(True/False); a program that turned
          focus reporting on (mode 1004) receives ESC [ I and ESC [ O.
  copy:   term.on_select = mcrfpy.clipboard.set; a completed drag puts the text on the clipboard.
  paste:  Ctrl+Shift+V in on_key pastes mcrfpy.clipboard.get() into the program.
Headless, so the clipboard is the engine's in-process store.
"""
import sys

import mcrfpy
from mcrfpy import automation

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


scene = mcrfpy.Scene("recipe591")
mcrfpy.current_scene = scene
term = mcrfpy.TerminalLayer(grid_size=(40, 6))
grid = mcrfpy.Grid(grid_size=(40, 6), texture=term.texture, pos=(0, 0), layers=[term])
scene.children.append(grid)
sent = []
term.on_output = sent.append

# --- the guide's focus recipe (section 7, Focus) ---
mcrfpy.window.on_focus = lambda: term.focus(True)
mcrfpy.window.on_unfocus = lambda: term.focus(False)
# ---

term.write("\x1b[?1004h")            # the program turns focus reporting on
sent.clear()
automation.loseFocus()
automation.gainFocus()
check(b"".join(sent) == b"\x1b[O\x1b[I", f"focus lost then gained reaches the program: {sent}")

# --- the guide's copy recipe (section 9) ---
term.on_select = mcrfpy.clipboard.set
# ---

term.write("\r\nhello clipboard")
mcrfpy.clipboard.set("")
row = 1
term.mouse((0, row), mcrfpy.MouseButton.LEFT, mcrfpy.InputState.PRESSED, mods="")
term.mouse((5, row), mods="")
term.mouse((5, row), mcrfpy.MouseButton.LEFT, mcrfpy.InputState.RELEASED, mods="")
check(mcrfpy.clipboard.get() == "hello", f"a drag copies to the clipboard: {mcrfpy.clipboard.get()!r}")


# --- the guide's paste hotkey (section 6) ---
def on_key(key, state):
    kb = mcrfpy.keyboard
    if kb.ctrl and kb.shift and key == mcrfpy.Key.V:
        if state == mcrfpy.InputState.PRESSED:
            term.paste(mcrfpy.clipboard.get())
        return True
    term.key(key, state)          # everything else goes to the program
    return True


scene.on_key = on_key
# ---

mcrfpy.clipboard.set("git status")
sent.clear()
automation.hotkey("ctrl", "shift", "v")
check(b"".join(sent) == b"git status", f"Ctrl+Shift+V pastes the clipboard: {sent}")

mcrfpy.window.on_focus = None
mcrfpy.window.on_unfocus = None

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
