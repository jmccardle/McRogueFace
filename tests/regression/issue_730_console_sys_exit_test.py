"""#730 (native console): sys.exit() typed at the developer console ends the game as a top-level
sys.exit() does (#557's deferred path, unchanged from the old ImGui console).

A child (headless, the tools enabled) types `sys.exit(3)` into the console from a Timer callback,
so it runs inside a frame: the exit is deferred (the automation call that typed it raises it
into the callback once the line ran, #557), the frame unwinds, step() re-raises the SystemExit
into the script, which does not catch it. The child must exit 3, run its atexit handler (#468)
and print no traceback.
"""
import os
import subprocess
import sys
import tempfile

DETECTOR_TIMEOUT = 30 * float(os.environ.get("MCRF_TIMEOUT_MULTIPLIER", "1"))

CHILD = r'''
import atexit, sys
import mcrfpy
from mcrfpy import automation
atexit.register(lambda: print("ATEXIT", flush=True))
mcrfpy.set_dev_console(True)
mcrfpy.current_scene = mcrfpy.Scene("exit730")
def go(timer, runtime):
    timer.stop()
    automation.keyDown("`"); automation.keyUp("`")      # open the console (focused)
    print("TYPING", flush=True)
    automation.typewrite("import sys; sys.exit(3)\n")
mcrfpy.Timer("go", go, 10)
for _ in range(20):
    mcrfpy.step(0.02)                                    # re-raises the SystemExit here
print("NOT REACHED", flush=True)
sys.exit(0)
'''

with tempfile.TemporaryDirectory(prefix="mcrf730_exit_", dir=os.getcwd()) as tmp:
    path = os.path.join(tmp, "child.py")
    with open(path, "w") as fh:
        fh.write(CHILD)
    try:
        p = subprocess.run([sys.executable, "--headless", "--exec", path], capture_output=True, text=True,
                           timeout=DETECTOR_TIMEOUT, cwd=tmp, stdin=subprocess.DEVNULL)
    except subprocess.TimeoutExpired:
        print("FAIL: child hung")
        sys.exit(1)

failures = []
if p.returncode != 3:
    failures.append(f"exit status {p.returncode}, want 3")
if "TYPING" not in p.stdout:
    failures.append("the callback did not run")
if "NOT REACHED" in p.stdout:
    failures.append("step() did not re-raise the SystemExit")
if "ATEXIT" not in p.stdout:
    failures.append("the atexit handler did not run")
if "Traceback" in p.stderr:
    failures.append("a traceback was printed")
for f in failures:
    print("FAIL: " + f)
if failures:
    print("stdout:\n" + p.stdout[-1500:] + "\nstderr:\n" + p.stderr[-1500:])
    sys.exit(1)
print("PASS")
sys.exit(0)
