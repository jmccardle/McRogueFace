#!/usr/bin/env python3
"""Run a shell (or any program) in a TerminalLayer -- the Python-side PTY pattern (#550).

LINUX ONLY and WINDOWED ONLY: it sets the window resolution, which raises "Cannot change
resolution in headless mode" under --headless (expected; the smoke test skips it). A demo, not a test. The engine has no PTY type, by design: a TerminalLayer only
turns bytes into cells (write) and input into bytes (on_output). This script supplies the
PTY with Python's standard library:

    child output  --os.read(pty)-->  term.write()          (polled by a 16 ms Timer)
    term.on_output  --to_child()-->  child input            (query replies and encoded keys;
                                                             what the PTY cannot take yet waits)
    scene.on_key  -->  term.key(key, state)                 (arrows, Enter, Ctrl/Alt combos, ...)
    scene.on_text -->  term.text(text)                      (typed characters)
    grid.on_click / on_move  -->  term.mouse(...)           (wheel, selection, mouse reports)

    cd build && ./mcrogueface ../tests/demo/terminal_pty_demo.py            # $SHELL
    cd build && ./mcrogueface ../tests/demo/terminal_pty_demo.py -- htop    # any program

The window closes when the program exits. MCRF_DEMO_SHOT=path.png saves a screenshot after
1.5 s. The developer-tool hotkeys are switched off so every key reaches the program.

The part between the region markers is section 5.2 of docs/terminal.md, verbatim
(tests/integration/terminal_guide_sync_test.py compares them), and
tests/integration/terminal_pty_test.py runs it.
"""
# region: guide
import fcntl
import os
import pty
import struct
import sys
import termios

import mcrfpy

if not sys.platform.startswith("linux"):
    print("this recipe needs Linux (pty.fork)")
    sys.exit(1)

COLS, ROWS = 100, 30
argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else [os.environ.get("SHELL", "/bin/sh")]

tex = mcrfpy.Texture.from_font(mcrfpy.default_font, 16,
                               codepoints=[(0x20, 0x7E), (0xA0, 0x17F), (0x2190, 0x21FF),
                                           (0x2500, 0x259F), (0x25A0, 0x25FF)])
WIDTH, HEIGHT = COLS * tex.sprite_width, ROWS * tex.sprite_height
WINSIZE = struct.pack("HHHH", ROWS, COLS, WIDTH, HEIGHT)

# --- the PTY (Python side) -------------------------------------------------------------------
pid, fd = pty.fork()
if pid == 0:  # child: become the program, attached to the PTY's slave side
    os.environ["TERM"] = "xterm-256color"
    os.environ.pop("COLUMNS", None)   # the program asks the PTY for its size
    os.environ.pop("LINES", None)
    try:
        fcntl.ioctl(0, termios.TIOCSWINSZ, WINSIZE)   # before the program starts
        os.execvp(argv[0], argv)
    finally:
        os._exit(127)
os.set_blocking(fd, False)

outbox = bytearray()   # input the PTY has not accepted yet


def flush_outbox():
    while outbox:
        try:
            sent = os.write(fd, outbox)   # may accept only part of it
        except BlockingIOError:
            return                        # the PTY is full: try again next tick
        del outbox[:sent]


def to_child(data):
    outbox.extend(data)
    flush_outbox()


# --- the terminal (engine side) ----------------------------------------------------------------
term = mcrfpy.TerminalLayer(texture=tex, grid_size=(COLS, ROWS), on_output=to_child)
term.background = mcrfpy.Color(16, 16, 24)
scene = mcrfpy.Scene("terminal")
grid = mcrfpy.Grid(grid_size=(COLS, ROWS), texture=tex, pos=(0, 0), layers=[term])
scene.children.append(grid)

window = mcrfpy.Window.get()
window.resolution = (WIDTH, HEIGHT)
window.game_resolution = (WIDTH, HEIGHT)   # one terminal pixel is one window pixel
window.console_key = None                  # `, F4 and F3 go to the program
window.explorer_key = None
window.profiler_key = None

scene.on_key = term.key
scene.on_text = term.text
term.on_select = print


def to_cell(pos):
    """Pixel position from a Grid mouse callback -> terminal cell, with fractions.
    Follows the grid's position (also inside a Frame), its zoom and its camera."""
    origin = grid.global_position
    x = (pos.x - origin.x - grid.w / 2) / grid.zoom + grid.center.x
    y = (pos.y - origin.y - grid.h / 2) / grid.zoom + grid.center.y
    return (x / term.texture.sprite_width, y / term.texture.sprite_height)


def on_click(pos, button, state):
    if button in (mcrfpy.MouseButton.SCROLL_UP, mcrfpy.MouseButton.SCROLL_DOWN):
        up = button == mcrfpy.MouseButton.SCROLL_UP
        if term.mouse_tracking:                    # the program asked for the mouse
            term.mouse(to_cell(pos), button)
        elif term.alt_screen and term.alternate_scroll:
            term.key(mcrfpy.Key.UP if up else mcrfpy.Key.DOWN)
        else:                                      # scroll the history
            term.scroll(3 if up else -3)
        return True
    # Buttons: reported to the program if it asked, otherwise a left drag selects.
    term.mouse(to_cell(pos), button, state)
    return True   # handled: the press captures the mouse, so the drag's release comes here


def on_move(pos):
    term.mouse(to_cell(pos))


grid.on_click = on_click
grid.on_move = on_move


def pump(timer, runtime):
    flush_outbox()
    while True:
        try:
            data = os.read(fd, 65536)
        except BlockingIOError:
            break
        except OSError:  # EIO: the program exited and the PTY closed
            data = b""
        if not data:  # the program ended: stop reading, reap it, quit
            timer.stop()
            os.waitpid(pid, 0)
            mcrfpy.exit()
            return
        term.write(data)
    if term.title:
        window.title = term.title


mcrfpy.Timer("pty", pump, 16)
scene.activate()
# endregion

# Not part of the recipe: the screenshot for MCRF_DEMO_SHOT.
if os.environ.get("MCRF_DEMO_SHOT"):
    from mcrfpy import automation

    def shot(timer, runtime):
        automation.screenshot(os.environ["MCRF_DEMO_SHOT"])

    shot_timer = mcrfpy.Timer("shot", shot, 1500, once=True)
