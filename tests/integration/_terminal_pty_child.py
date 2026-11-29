"""Child engine for terminal_pty_test.py: runs the guide's PTY recipe, windowed, and drives it.

The recipe (region `guide` of tests/demo/terminal_pty_demo.py, which is section 5.2 of
docs/terminal.md) sets window.resolution, which a headless engine refuses, so it runs in a
windowed child. It is executed as it is, with sys.argv in the form the guide gives
(`term.py -- /bin/sh -c PROGRAM`). mcrfpy.exit is wrapped, not replaced: the wrapper
prints the outcome as one `RESULT {...}` line, then calls the real exit.

CASE_PTY selects the input: "type" types a line once the program prints "ready";
"paste" pastes PASTE_PTY bytes once it does.
"""
import importlib.util
import os
import signal
import sys
from pathlib import Path

import mcrfpy
from mcrfpy import automation

ROOT = Path(__file__).resolve().parent.parent.parent
DEMO = ROOT / "tests" / "demo" / "terminal_pty_demo.py"
CASE = os.environ["CASE_PTY"]
PROGRAM = os.environ["PROGRAM_PTY"]
DEADLINE_MS = float(os.environ["DEADLINE_PTY_MS"])

spec = importlib.util.spec_from_file_location("snippet_regions", ROOT / "tools" / "snippet_regions.py")
regions = importlib.util.module_from_spec(spec)
spec.loader.exec_module(regions)

ns = {"__name__": "__main__"}
acted = []
real_exit = mcrfpy.exit


def reaped(pid):
    try:
        os.waitpid(pid, os.WNOHANG)
    except ChildProcessError:
        return True
    return False


def report(timed_out):
    result = {
        "case": CASE,
        "timed_out": timed_out,
        "acted": bool(acted),
        "screen": ns["term"].screen_text(),
        "reaped": reaped(ns["pid"]),
        "outbox": len(ns["outbox"]),
        "current_scene": mcrfpy.current_scene is ns["scene"],
    }
    print("RESULT " + repr(result), flush=True)


def exit_hook():
    report(False)
    real_exit()


mcrfpy.exit = exit_hook
sys.argv = [str(DEMO), "--", "/bin/sh", "-c", PROGRAM]
exec(compile(regions.region_text(DEMO.read_text(encoding="utf-8"), "guide"),
             f"{DEMO}:guide", "exec"), ns)


def drive(timer, runtime):
    term = ns["term"]
    if runtime > DEADLINE_MS:                  # the recipe never saw the program end
        timer.stop()
        try:
            os.kill(ns["pid"], signal.SIGKILL)
        except ProcessLookupError:
            pass
        report(True)
        try:
            os.waitpid(ns["pid"], 0)
        except ChildProcessError:
            pass
        real_exit()
        return
    if acted or "ready" not in term.screen_text():
        return
    acted.append(True)
    if CASE == "type":
        automation.typeText("hi")
        automation.keyDown("enter")
        automation.keyUp("enter")
    elif CASE == "paste":
        term.paste("z" * int(os.environ["PASTE_PTY"]), allow_unsafe=True)
    else:
        raise ValueError(f"unknown CASE_PTY {CASE!r}")


driver = mcrfpy.Timer("pty_driver", drive, 16)
