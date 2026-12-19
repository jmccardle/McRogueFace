"""#650: the developer console's font is the engine's own: found next to the engine, from any cwd.

Since #730 the console is native and draws with theme.font (None: mcrfpy.default_font, the
engine font next to the binary); this keeps the original report's scenario.

It was loaded from ./assets/McRogueFaceMono-Regular.ttf, relative to the working directory. A
windowed engine started anywhere else handed ImGui a missing file: a debug or sanitizer
build aborted (IM_ASSERT "Could not load font file!", rc -6) before the script ran, and a
release build fell back to ImGui's built-in font without a word. The suite's windowed
children run in scratch directories, which is how this surfaced (#584, #601, #606, #613
under `make asan-test`).

A windowed child in an empty directory must run, open the console, draw a frame with it,
and exit 0, with no "not found" warning (the engine's assets/ is next to the binary).
"""
import os
import subprocess
import sys
import tempfile

DETECTOR_TIMEOUT = 30 * float(os.environ.get("MCRF_TIMEOUT_MULTIPLIER", "1"))

CHILD = r'''
import mcrfpy, sys
from mcrfpy import automation
mcrfpy.Scene("font").activate()
def go(timer, runtime):
    timer.stop()
    automation.keyDown("`"); automation.keyUp("`")   # open the console: it draws with the font
    mcrfpy.Timer("done", lambda t, r: (print("RAN", flush=True), sys.exit(0)), 50)
mcrfpy.Timer("go", go, 50)
'''

with tempfile.TemporaryDirectory(prefix="mcrf_font_", dir=os.getcwd()) as tmp:
    assert not os.path.exists(os.path.join(tmp, "assets"))
    path = os.path.join(tmp, "child.py")
    with open(path, "w") as fh:
        fh.write(CHILD)
    try:
        p = subprocess.run([sys.executable, "--exec", path], capture_output=True, text=True,
                           timeout=DETECTOR_TIMEOUT, cwd=tmp, stdin=subprocess.DEVNULL)
    except subprocess.TimeoutExpired:
        print("FAIL: windowed child hung")
        sys.exit(1)

failures = []
if p.returncode != 0 or "RAN" not in p.stdout:
    failures.append("windowed child from an empty cwd: rc=%d\n%s\n%s"
                    % (p.returncode, p.stdout[-800:], p.stderr[-800:]))
if "not found" in p.stderr:
    failures.append("the console font was not found next to the engine:\n" + p.stderr[-800:])

for f in failures:
    print("FAIL: " + f)
if failures:
    sys.exit(1)
print("PASS")
sys.exit(0)
