"""Shared driver for issue_585_* and issue_606_* (underscore: not a test).

Runs _vp3d_capture_child.py in a child engine (headless or windowed) and checks the measured
screenshot: the 3D frame is there (each kind of content shows up, the bg is not everything)
and the 2D drawn before and after the viewport is intact.
"""
import ast
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
CHILD = os.path.join(HERE, "_vp3d_capture_child.py")
GREEN, MAGENTA, BLACK = (0, 200, 0), (255, 0, 255), (0, 0, 0)
VP_AREA = 512 * 384
# The child's deadline scales with the runner's (x10 debug, x30 TSan), so a slow instrumented
# engine is not reported as a hang; the runner's own timeout still bounds the test.
CHILD_TIMEOUT = 120 * float(os.environ.get("MCRF_TIMEOUT_MULTIPLIER", "1"))
failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def run(case, windowed):
    out_dir = tempfile.mkdtemp(prefix="mcrf3dcap_")
    env = dict(os.environ, CASE_3D=case, OUT_3D=out_dir)
    cmd = [sys.executable] + ([] if windowed else ["--headless"]) + ["--exec", CHILD]
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=CHILD_TIMEOUT, env=env, cwd=os.getcwd())
    except subprocess.TimeoutExpired:
        check(False, "%s (windowed=%s) timed out" % (case, windowed))
        return None
    finally:
        shutil.rmtree(out_dir, ignore_errors=True)
    lines = [l for l in r.stdout.splitlines() if l.startswith("RESULT ")]
    if r.returncode != 0 or len(lines) != 1:
        check(False, "%s (windowed=%s) ran: rc=%d\n%s\n%s" % (case, windowed, r.returncode, r.stdout, r.stderr))
        return None
    return ast.literal_eval(lines[0][len("RESULT "):])


def check_frame(m, label):
    """m: the child's measure() dict for one image."""
    vp = m["vp"]
    print("  %s: %r" % (label, m))
    check(m["size"] == (1024, 768), "%s: 1024x768 image" % label)
    # The 3D content. Thresholds are a fraction of what renders (see the commit / report):
    # each kind must be clearly present, and the background must neither be everything (the
    # #585 placeholder) nor nothing (the #606 black frame).
    check(VP_AREA * 0.05 < vp["bg"] < VP_AREA * 0.9, "%s: viewport shows its bg_color sky, not only it (bg=%d)" % (label, vp["bg"]))
    check(vp["green"] > 5000, "%s: terrain (build_terrain) visible (green=%d)" % (label, vp["green"]))
    check(vp["red"] > 1000, "%s: voxel layer visible (red=%d)" % (label, vp["red"]))
    check(vp["yellow"] > 300, "%s: billboard visible (yellow=%d)" % (label, vp["yellow"]))
    # The 2D around it.
    check(m["under"] == GREEN, "%s: Frame drawn before the viewport intact: %r" % (label, m["under"]))
    check(m["over"] == MAGENTA, "%s: Frame drawn after the viewport intact: %r" % (label, m["over"]))
    check(m["outside"] == BLACK, "%s: window clear colour outside: %r" % (label, m["outside"]))


def run_cases(windowed, cases):
    mode = "windowed" if windowed else "headless"
    for case in cases:
        print("== %s %s" % (mode, case))
        r = run(case, windowed)
        if not r:
            continue
        if case == "twice":
            check_frame(r["first"], "%s twice/1" % mode)
        if case == "after":
            check_frame(r["shot"], "%s after/screenshot" % mode)
            check_frame(r["m"], "%s after/X window" % mode)
        else:
            check_frame(r["m"], "%s %s" % (mode, case))
        if case == "basic":
            check(r["entity_diff"] > 300, "%s: Entity3D visible (hiding it changes %d pixels)" % (mode, r["entity_diff"]))


def finish():
    if failures:
        print("FAIL: %d check(s) failed" % len(failures))
        sys.exit(1)
    print("PASS")
    sys.exit(0)
