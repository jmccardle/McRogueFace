"""A real program on a PTY in a TerminalLayer: the guide's recipe, gated (Linux).

The layer does no I/O; hosting a program is the embedder's code: pty.fork(), the
window size through TIOCSWINSZ, a non-blocking master fd, a Timer that reads it into
term.write(), and on_output writing the encoded input back to it. This runs that
recipe headless with a step() loop and a /bin/sh program that prints a prompt, reads a
line and echoes it, and checks the whole round trip: the program's output reaches the
screen, keys typed through scene.on_key / on_text (injected with `automation`) reach the
program, and the program's exit is seen (EOF / EIO on the fd) and reaped with waitpid.

tests/demo/terminal_pty_demo.py is the interactive version; it is a demo, not a test.

Linux only: Python's pty module needs a Unix PTY, and Windows (ConPTY) has no recipe.
"""
import sys

if not sys.platform.startswith("linux"):
    print(f"SKIP: the PTY recipe is Linux-only (sys.platform is {sys.platform!r})")
    sys.exit(0)

import fcntl
import os
import pty
import signal
import struct
import termios
import time

import mcrfpy
from mcrfpy import automation

COLS, ROWS = 40, 8
DEADLINE_S = 5.0                               # under run_tests.py's 10 s timeout, so a failure reports
PROGRAM = 'printf "ready\\n"; read x; printf "got:%s\\n" "$x"'

pid, fd = pty.fork()
if pid == 0:                                   # the child: become the program
    os.environ["TERM"] = "xterm-256color"
    try:
        os.execvp("/bin/sh", ["/bin/sh", "-c", PROGRAM])
    finally:
        os._exit(127)

status = []                                    # the child's wait status, once reaped


def reap():
    """waitpid the child (blocking): it has closed the PTY, so it has exited or is exiting."""
    if not status:
        status.append(os.waitpid(pid, 0)[1])


try:
    term = mcrfpy.TerminalLayer(grid_size=(COLS, ROWS), on_output=lambda data: os.write(fd, data))
    tex = term.texture
    fcntl.ioctl(fd, termios.TIOCSWINSZ,
                struct.pack("HHHH", ROWS, COLS, COLS * tex.sprite_width, ROWS * tex.sprite_height))
    os.set_blocking(fd, False)

    scene = mcrfpy.Scene("pty")
    grid = mcrfpy.Grid(grid_size=(COLS, ROWS), texture=tex, layers=[term])
    scene.children.append(grid)
    mcrfpy.current_scene = scene
    scene.on_key = term.key
    scene.on_text = term.text

    def pump(timer, runtime):
        while True:
            try:
                data = os.read(fd, 65536)
            except BlockingIOError:
                return                         # nothing more this tick
            except OSError:                    # EIO: the program closed the PTY
                data = b""
            if not data:
                timer.stop()
                reap()
                return
            term.write(data)

    timer = mcrfpy.Timer("pty_pump", pump, 16)

    sent = False
    deadline = time.monotonic() + DEADLINE_S
    while not status and time.monotonic() < deadline:
        mcrfpy.step(0.016)
        time.sleep(0.005)
        if not sent and "ready" in term.screen_text():
            automation.typeText("hi")
            automation.keyDown("enter")
            automation.keyUp("enter")
            sent = True

    screen = term.screen_text()
    if not sent:
        print(f"FAIL: the program's prompt never reached the screen in {DEADLINE_S} s: {screen!r}")
        sys.exit(1)
    if not status:
        print(f"FAIL: the program did not exit within {DEADLINE_S} s: {screen!r}")
        sys.exit(1)
    if "got:hi" not in screen.splitlines():
        print(f"FAIL: the typed line did not reach the program and come back: {screen!r}")
        sys.exit(1)
    code = os.waitstatus_to_exitcode(status[0])
    if code != 0:
        print(f"FAIL: the program exited with {code}")
        sys.exit(1)
finally:
    if not status:                             # failed early: leave no child behind
        try:
            os.kill(pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        reap()
    os.close(fd)

print("PASS")
sys.exit(0)
