"""The TerminalLayer guide's recipes, driven through their callbacks.

The snippet harness runs a snippet to its end and takes the screenshot; it never calls
the callbacks the snippet installs (#544). Snippets 512 (a program on on_output, the
keyboard wiring) and 513 (pixel -> cell, the wheel recipe, mouse forwarding, selection)
are almost all callbacks, so this test runs each one and then delivers real input
events with `automation`, the way a player would, and checks what the terminal did.

Nothing here calls term.key / term.mouse directly: every event goes through the
scene's on_key / on_text and the grid's on_click / on_move that the snippets set, so
removing one of those assignments from a snippet fails this test.
"""
import runpy
import sys
from pathlib import Path

import mcrfpy
from mcrfpy import automation

SNIPPETS = Path(__file__).resolve().parent.parent / "snippets"


def step():
    mcrfpy.step(0.016)


def check(cond, what):
    if not cond:
        print(f"FAIL: {what}")
        sys.exit(1)


# --- 512: a program written in Python, wired to the keyboard ------------------------
s512 = runpy.run_path(str(SNIPPETS / "512_terminal_program.py"))
term = s512["term"]

automation.typeText("abc"); step()
automation.keyDown("backspace"); automation.keyUp("backspace"); step()
automation.keyDown("enter"); automation.keyUp("enter"); step()
screen = term.screen_text()
# typed "abc", Backspace erased the c, Enter made the program answer in upper case
check("> ab\nAB\n>" in screen, f"512: typed line and reply on screen, got {screen!r}")

# --- 513: wheel, drag-select, and forwarding to a program that asked for the mouse ---
s513 = runpy.run_path(str(SNIPPETS / "513_terminal_mouse.py"))
term, grid, status = s513["term"], s513["grid"], s513["status"]
check(mcrfpy.current_scene is not None and grid in mcrfpy.current_scene.children,
      "513's scene is the current one")
cw, ch = term.texture.sprite_width, term.texture.sprite_height
gx, gy = grid.x, grid.y


def cell_px(col, row):
    """A pixel just inside a cell's left edge (before its middle) on the grid."""
    return (gx + col * cw + 1, gy + row * ch + 3)


step()
term.clear_selection()       # the snippet left its own demonstration selection
term.scroll_offset = 0
check(not term.mouse_tracking, "513: the program has mouse reporting off")

inside = (gx + 8, gy + 8)
automation.scroll(1, inside); step()
check(term.scroll_offset == 3, f"513: wheel up scrolls history by 3, got {term.scroll_offset}")
automation.scroll(-1, inside); step()
check(term.scroll_offset == 0, f"513: wheel down returns to live, got {term.scroll_offset}")

selected = []
user_on_select = term.on_select


def spy(text):
    selected.append(text)
    user_on_select(text)


term.on_select = spy
automation.mouseDown(cell_px(5, 1)); step()
automation.moveTo(cell_px(12, 1)); step()
automation.mouseUp(cell_px(12, 1)); step()
# Row 1 of the live screen is "line 31: the quick brown fox"; cells 5..11 are "31: the".
check(selected == ["31: the"], f"513: drag across row 1 selects '31: the', on_select got {selected}")
check(term.selected_text() == "31: the", f"513: selected_text(), got {term.selected_text()!r}")
check(status.text == "selected: '31: the'", f"513: on_select updated the caption, got {status.text!r}")

out = []
term.on_output = out.append
term.write(b"\x1b[?1000h\x1b[?1006h")        # the program asks for clicks, in SGR format
check(term.mouse_tracking, "513: mode 1000 turns mouse_tracking on")
automation.click(cell_px(2, 3)); step()
automation.scroll(1, inside); step()
check(out == [b"\x1b[<0;3;4M", b"\x1b[<0;3;4m", b"\x1b[<64;1;1M"],
      f"513: click at cell (2, 3) and a wheel step reported to the program, got {out}")
check(term.scroll_offset == 0, "513: a reported wheel step does not scroll the history")
check(term.selected_text() is None, "513: a click reported to the program cleared the selection")

print("PASS")
sys.exit(0)
