"""#568 -- a capture is drawn when it is asked for: draw, then capture.

automation.screenshot() and Window.screenshot() render the scene's current state into an
offscreen target and save that, synchronously, wherever they are called. So inside ONE
timer callback, captures with a change between them each show the state at their call:
the 2nd, 3rd and Nth in-callback capture are not a stale earlier frame (the defect: headless
returned whatever was drawn at the last capture outside a frame, windowed the previous
presented frame). Headless and windowed agree pixel for pixel on the first capture.

Each mode runs in a child engine (_issue_568_child.py); the suite runs under xvfb-run.
"""
import ast
import os
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _png  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
CHILD = os.path.join(HERE, "_issue_568_child.py")
COLOURS = [(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0)]
failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def run(windowed, out_dir):
    env = dict(os.environ, OUT_568=out_dir)
    cmd = [sys.executable] + ([] if windowed else ["--headless"]) + ["--exec", CHILD]
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=120, env=env,
                           cwd=os.getcwd())
    except subprocess.TimeoutExpired:
        check(False, "windowed=%s timed out" % windowed)
        return None
    lines = [l for l in r.stdout.splitlines() if l.startswith("RESULT ")]
    if r.returncode != 0 or len(lines) != 1:
        check(False, "windowed=%s: rc=%d\n%s\n%s" % (windowed, r.returncode, r.stdout, r.stderr))
        return None
    return ast.literal_eval(lines[0][len("RESULT "):])


base = tempfile.mkdtemp(prefix="mcrf568_")
pixels = {}
try:
    for windowed in (False, True):
        mode = "windowed" if windowed else "headless"
        out_dir = os.path.join(base, mode)
        os.makedirs(out_dir)
        r = run(windowed, out_dir)
        if not r:
            continue
        check(r["pxs"] == COLOURS,
              "%s: each in-callback capture shows the state at its call: %r" % (mode, r["pxs"]))
        check(r["distinct"], "%s: successive in-callback captures with changes between differ" % mode)
        if windowed and r["size"] != [1024, 768]:
            print("  (windowed resolution %r: skipping the pixel-for-pixel comparison)" % r["size"])
            continue
        pixels[mode] = _png.read_png(r["first"])
    if len(pixels) == 2:
        check(pixels["headless"] == pixels["windowed"],
              "headless and windowed in-callback captures agree pixel for pixel")
finally:
    shutil.rmtree(base, ignore_errors=True)

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
