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

# A program in button-event mode (1002: tmux, vim, mc, htop) is told about a drag. The
# snippet's on_move is plain motion, term.mouse(to_cell(pos)): the layer names the button
# it saw pressed (#595), so the drag reaches the program as motion code 32.
out.clear()
term.write(b"\x1b[?1000l\x1b[?1002h")
check(term.mouse_tracking, "513: mode 1002 turns mouse_tracking on")
automation.mouseDown(cell_px(2, 3)); step()
automation.moveTo(cell_px(6, 3)); step()
automation.mouseUp(cell_px(6, 3)); step()
automation.moveTo(cell_px(8, 3)); step()        # no button held: 1002 reports nothing
check(out == [b"\x1b[<0;3;4M", b"\x1b[<32;7;4M", b"\x1b[<0;7;4m"],
      f"513: a 1002 drag from cell (2, 3) to (6, 3) reported press, motion, release, got {out}")


engine_cells = []
grid.on_cell_click = lambda cell, button, state: engine_cells.append((int(cell.x), int(cell.y)))


def click_cell(col, row):
    """Click the middle of a cell wherever the grid is drawn (its parent's offset, its
    zoom and its camera). The engine's own on_cell_click must agree that this pixel is
    that cell, so the check does not rest on this test's arithmetic."""
    origin = grid.global_position
    x = origin.x + grid.w / 2 + ((col + 0.5) * cw - grid.center.x) * grid.zoom
    y = origin.y + grid.h / 2 + ((row + 0.5) * ch - grid.center.y) * grid.zoom
    out.clear()
    engine_cells.clear()
    automation.click((x, y)); step()
    check(engine_cells == [(col, row), (col, row)],
          f"513: the engine places pixel ({x}, {y}) in cell ({col}, {row}), got {engine_cells}")
    return list(out)


# The same grid inside a Frame: grid.x is relative to the Frame, the callbacks get window
# pixels, and to_cell must follow global_position.
frame = mcrfpy.Frame(pos=(100, 60), size=(700, 400))
mcrfpy.current_scene.children.append(frame)
frame.children.append(grid)                     # moves the grid out of the scene
grid.pos = (20, 30)
step()
check(grid.global_position.x == 120 and grid.global_position.y == 90,
      f"513: the grid is drawn at the Frame's offset, got {grid.global_position}")
got = click_cell(4, 1)
check(got == [b"\x1b[<0;5;2M", b"\x1b[<0;5;2m"],
      f"513: a click on cell (4, 1) of a grid inside a Frame reports that cell, got {got}")

# Zoomed, and with the camera moved: still the cell under the pointer.
grid.zoom = 2.0
step()
got = click_cell(2, 3)
check(got == [b"\x1b[<0;3;4M", b"\x1b[<0;3;4m"],
      f"513: a click on cell (2, 3) at zoom 2 reports that cell, got {got}")
grid.center = (grid.center.x + 3 * cw, grid.center.y + 2 * ch)
step()
got = click_cell(9, 5)
check(got == [b"\x1b[<0;10;6M", b"\x1b[<0;10;6m"],
      f"513: a click on cell (9, 5) at zoom 2 with the camera moved reports that cell, got {got}")

print("PASS")
sys.exit(0)
