"""#731 (join): mcrfpy.mouse's real-time button state never aborts the process.

`071_mouse_state` aborted on the SDL3 build in the B4 branch: the B0 skeleton's
platform::isButtonPressed threw "not implemented", and PyMouse called it with no handler, so
the C++ exception left a Python getter and the process died (exit -6). B3 implemented the query
(SDL_GetGlobalMouseState) and made PyMouse turn any failure into RuntimeError; nothing pinned
either. This does:

  1. with a display (the suite runs under Xvfb): mouse.left/middle/right are bools, from the
     main thread at top level, inside a Timer callback (where the snippet reads them) and from
     a background thread holding mcrfpy.lock(); repr(mcrfpy.mouse) works;
  2. with no display (a child with DISPLAY and WAYLAND_DISPLAY removed): each of them, and
     repr(mcrfpy.mouse), raises RuntimeError, and the child exits 0 (no abort).

Runs on the SFML and SDL3 builds.
"""
import os
import subprocess
import sys
import threading
import time

import mcrfpy

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def states():
    m = mcrfpy.mouse
    return (m.left, m.middle, m.right)


# --- 1. with a display ---
if os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY"):
    s = states()
    check(all(type(v) is bool for v in s), "top level: buttons are bools %r" % (s,))
    check(repr(mcrfpy.mouse).startswith("<Mouse "), "repr(mouse) works")

    out = {}

    def worker():
        try:
            with mcrfpy.lock():
                out["thread"] = states()
        except Exception as e:   # reported, not swallowed: the check below fails on it
            out["thread"] = e

    t = threading.Thread(target=worker)
    t.start()
    # The lock opens once per frame, for a thread already waiting: step until it is done.
    deadline = time.monotonic() + 20
    while t.is_alive() and time.monotonic() < deadline:
        mcrfpy.step(0.016)
        time.sleep(0.005)
    t.join(1)
    v = out.get("thread")
    check(isinstance(v, tuple) and all(type(b) is bool for b in v),
          "a thread holding mcrfpy.lock(): buttons are bools (%r)" % (v,))

    seen = {}
    mcrfpy.current_scene = mcrfpy.Scene("i731m")

    def on_timer(timer, runtime):
        seen["timer"] = states()
        timer.stop()

    mcrfpy.Timer("i731m", on_timer, 10)
    for _ in range(5):
        mcrfpy.step(0.016)
    v = seen.get("timer")
    check(isinstance(v, tuple) and all(type(b) is bool for b in v),
          "inside a Timer callback: buttons are bools (%r)" % (v,))
else:
    print("  note: no display in this process; only the no-display child runs")

# --- 2. with no display ---
probe = r'''
import mcrfpy
for name in ("left", "middle", "right", "repr"):
    try:
        v = repr(mcrfpy.mouse) if name == "repr" else getattr(mcrfpy.mouse, name)
        print("VALUE", name, type(v).__name__, v)
    except RuntimeError as e:
        print("RAISED", name, e)
print("DONE")
'''
env = {k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY")}
env["ALSOFT_DRIVERS"] = "null"
env["SDL_AUDIO_DRIVER"] = "dummy"
try:
    r = subprocess.run([sys.executable, "--headless", "-c", probe], capture_output=True, text=True,
                       timeout=30, env=env, cwd=os.path.dirname(sys.executable))
except subprocess.TimeoutExpired:
    r = None
check(r is not None and r.returncode == 0 and "DONE" in r.stdout,
      "no display: the child exits 0 (rc=%s)%s" % (
          r and r.returncode, "" if r and r.returncode == 0 else
          "\n--- stdout:\n%s\n--- stderr:\n%s" % (r and r.stdout[-600:], r and r.stderr[-900:])))
if r is not None:
    for name in ("left", "middle", "right", "repr"):
        lines = [l for l in r.stdout.splitlines() if l.split()[1:2] == [name]]
        raised = any(l.startswith("RAISED %s " % name) for l in lines)
        check(raised,
              "no display: mouse.%s raises RuntimeError (got %r)" % (name, lines))

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
