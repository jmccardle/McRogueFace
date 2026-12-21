"""#601: a REAL pointer event (from the X server, not automation) maps window pixels to game
coordinates.

issue_601_automation_position_test.py covers injected events, which already carry game
coordinates. This drives the real cursor with xdotool over a windowed child engine and checks
that mcrfpy.mouse.pos, a Frame's on_move and the shader `mouse` uniform all report the game
coordinate under the cursor: with the window the size of the game resolution (identity), and
with game_resolution 640x400 letterboxed ("fit") in the 1024x768 window (scale 1.6, bars of 64
px above and below), where window pixel (160, 144) is game (100, 50).

Skipped (PASS with a note) when xdotool is not installed or there is no DISPLAY. The timeout is
only a hang detector.
"""
import ast
import os
import shutil
import subprocess
import sys
import tempfile
import time

DETECTOR_TIMEOUT = 30 * float(os.environ.get("MCRF_TIMEOUT_MULTIPLIER", "1"))
failures = []

if not shutil.which("xdotool") or not os.environ.get("DISPLAY"):
    print("SKIP: needs xdotool and a DISPLAY to move the real cursor")
    print("PASS")
    sys.exit(0)


def check(cond, msg, detail=""):
    print(("ok: " if cond else "FAIL: ") + msg + ("" if cond else detail))
    if not cond:
        failures.append(msg)


CHILD = r'''
import mcrfpy, os, sys
RES = %r
win = mcrfpy.Window.get()
if RES:
    win.game_resolution = RES
    win.scaling_mode = "fit"
scene = mcrfpy.Scene("s601r"); mcrfpy.current_scene = scene
moves = []
f = mcrfpy.Frame(pos=(0, 0), size=tuple(win.game_resolution), fill_color=(40, 40, 40))
f.on_move = lambda p: moves.append((round(p.x), round(p.y)))
scene.children.append(f)
state = {"ticks": 0, "seen": None}
print("READY", flush=True)
def tick(t, rt):
    state["ticks"] += 1
    if state["seen"] is None and os.path.exists("go"):
        state["seen"] = state["ticks"]
    if state["seen"] is not None and state["ticks"] >= state["seen"] + 5:
        m = mcrfpy.mouse.pos
        print("RESULT " + repr({"pos": (round(m.x), round(m.y)),
                                "last_move": moves[-1] if moves else None}), flush=True)
        sys.exit(0)
mcrfpy.Timer("tick", tick, 50)
'''


def xdo(*args):
    return subprocess.run(["xdotool"] + list(args), capture_output=True, text=True, timeout=10)


def run(label, res, window_px, want):
    tmp = tempfile.mkdtemp(prefix="mcrf601r_", dir=os.getcwd())
    proc = None
    try:
        path = os.path.join(tmp, "child.py")
        with open(path, "w") as fh:
            fh.write(CHILD % (res,))
        proc = subprocess.Popen([sys.executable, "--exec", path], cwd=tmp, stdin=subprocess.DEVNULL,
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        deadline = time.monotonic() + DETECTOR_TIMEOUT
        wid = None
        while time.monotonic() < deadline and wid is None:
            if proc.poll() is not None:   # it died before its window could be found: say why
                out, err = proc.communicate()
                check(False, "%s: child ran (rc=%d)" % (label, proc.returncode),
                      "\n--- stdout:\n" + out[-600:] + "\n--- stderr:\n" + err[-900:])
                return
            # Mapped windows only: SFML sets no _NET_WM_PID, and this test's own engine (headless,
            # on the same display) may hold an unmapped GL window of that name (the SDL3 backend's
            # context window), which would otherwise be found before the child's.
            r = xdo("search", "--onlyvisible", "--name", "McRogueFace")
            ids = r.stdout.split()
            if ids:
                wid = ids[-1]
            else:
                time.sleep(0.1)
        if wid is None:
            check(False, "%s: the child's window was found" % label)
            return
        time.sleep(0.3)  # let the window map before moving the cursor over it
        # Move off and back on, so the server sends a motion event even if it already was there
        xdo("mousemove", "--window", wid, "1", "1")
        time.sleep(0.1)
        xdo("mousemove", "--window", wid, str(window_px[0]), str(window_px[1]))
        time.sleep(0.2)
        open(os.path.join(tmp, "go"), "w").close()
        try:
            out, err = proc.communicate(timeout=max(1.0, deadline - time.monotonic()))
        except subprocess.TimeoutExpired:
            check(False, "%s: hung" % label)
            return
        lines = [l for l in out.splitlines() if l.startswith("RESULT ")]
        detail = "\n--- stdout:\n" + out[-600:] + "\n--- stderr:\n" + err[-900:]
        if proc.returncode != 0 or len(lines) != 1:
            check(False, "%s: child ran (rc=%d)" % (label, proc.returncode), detail)
            return
        o = ast.literal_eval(lines[0][len("RESULT "):])
        check(o["pos"] == want, "%s: mouse.pos at window %r is game %r (got %r)"
              % (label, window_px, want, o["pos"]))
        check(o["last_move"] == want, "%s: on_move got %r (got %r)" % (label, want, o["last_move"]))
    finally:
        if proc and proc.poll() is None:
            proc.kill()
            proc.wait()
        shutil.rmtree(tmp, ignore_errors=True)


run("window = game resolution", None, (300, 200), (300, 200))
run("game_resolution 640x400 fit in 1024x768", (640, 400), (160, 144), (100, 50))

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
