"""A real program on a PTY in a TerminalLayer: the guide's recipe, gated (Linux).

The layer does no I/O; hosting a program is the embedder's code. That code is the
listing in section 5.2 of docs/terminal.md, which is region `guide` of
tests/demo/terminal_pty_demo.py (terminal_guide_sync_test.py holds them equal). This
test runs THAT region, not a copy of it. The recipe sets window.resolution, which a
headless engine refuses, so each case runs it in a windowed child engine
(_terminal_pty_child.py; the suite runs under Xvfb) with a /bin/sh program:

1. "type": the program prints a prompt, reads a line and echoes it. Its output reaches
   the screen, keys typed through scene.on_key / on_text (injected with `automation`)
   reach it, and its exit is seen (EOF / EIO on the fd), reaped, and answered with
   mcrfpy.exit().
2. "paste": 100,000 bytes pasted into a program that counts them. on_output must keep
   what the PTY does not accept at once and send it later, or the count falls short
   and the program waits forever.

Linux only: Python's pty module needs a Unix PTY, and Windows (ConPTY) has no recipe.
"""
import sys

if not sys.platform.startswith("linux"):
    print(f"SKIP: the PTY recipe is Linux-only (sys.platform is {sys.platform!r})")
    sys.exit(0)

import ast
import os
import subprocess

CHILD = os.path.join(os.path.dirname(os.path.abspath(__file__)), "_terminal_pty_child.py")
# Failure detectors, scaled like run_tests' own timeout (MCRF_TIMEOUT_MULTIPLIER: 5 under
# ASan), so that the two cases still fit inside it there as they do here.
_SCALE = float(os.environ.get("MCRF_TIMEOUT_MULTIPLIER", "1"))
DEADLINE_MS = int(3000 * _SCALE)  # inside the child: the program must have ended by then
TIMEOUT_S = 4.5 * _SCALE          # the child engine as a whole; two cases stay under run_tests' 10 s
PASTE = 100_000


def fail(msg):
    print(f"FAIL: {msg}")
    sys.exit(1)


def run(case, program, **extra):
    env = dict(os.environ, CASE_PTY=case, PROGRAM_PTY=program,
               DEADLINE_PTY_MS=str(DEADLINE_MS), **extra)
    try:
        r = subprocess.run([sys.executable, "--exec", CHILD], capture_output=True, text=True,
                           timeout=TIMEOUT_S, env=env, cwd=os.getcwd())
    except subprocess.TimeoutExpired as e:
        fail(f"{case}: the child engine did not finish in {TIMEOUT_S} s\n{e.stdout}\n{e.stderr}")
    lines = [l for l in r.stdout.splitlines() if l.startswith("RESULT ")]
    if r.returncode != 0 or len(lines) != 1:
        fail(f"{case}: rc={r.returncode}, {len(lines)} RESULT lines\n{r.stdout}\n{r.stderr}")
    out = ast.literal_eval(lines[0][len("RESULT "):])
    if not out["current_scene"]:
        fail(f"{case}: the recipe's scene is not the current one")
    if not out["acted"]:
        fail(f"{case}: the program's prompt never reached the screen: {out['screen']!r}")
    if out["timed_out"]:
        fail(f"{case}: the recipe did not see the program end within {DEADLINE_MS} ms "
             f"({out['outbox']} bytes still in outbox): {out['screen']!r}")
    if not out["reaped"]:
        fail(f"{case}: the recipe called mcrfpy.exit() without reaping the program")
    return out["screen"]


# --- 1: type a line, read the answer, see the exit ----------------------------------
screen = run("type", 'printf "ready\\n"; read x; printf "got:%s\\n" "$x"')
if "got:hi" not in screen.splitlines():
    fail(f"type: the typed line did not reach the program and come back: {screen!r}")

# --- 2: a paste larger than the PTY accepts at once ---------------------------------
screen = run("paste", f'stty raw -echo; printf "ready\\n"; head -c {PASTE} | wc -c',
             PASTE_PTY=str(PASTE))
if str(PASTE) not in screen.split():
    fail(f"paste: the program counted something other than {PASTE} bytes: {screen!r}")

print("PASS")
sys.exit(0)
