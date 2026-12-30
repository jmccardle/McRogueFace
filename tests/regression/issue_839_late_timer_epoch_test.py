"""
Regression test for #839 -- a Timer made, restarted, started or resumed late in a slow callback
fired early in windowed play. Its epoch was simulation_time_ms, which stands still during a
frame; the next frame's dt then includes the whole callback, so time from before the timer
(re)started counted towards its interval.

No check depends on how fast anything runs. A windowed child sleeps in a callback, reads how
long it has been in there (`spent`), then (re)starts a timer. Both are compared on one clock,
the simulation clock: with the callback's frame at `sim`, a timer started after `spent` ms
is due at sim + spent + interval or later, and no later than the next frame's clock + interval.
"""
import json
import os
import subprocess
import sys

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        failures.append(msg)


CHILD = r'''
import json, sys, time
import mcrfpy

INTERVAL = 200
out = {"deadlines": {}}
now = lambda: mcrfpy.metrics.simulation_time_ms

def fire(name):
    def cb(timer, deadline):
        out.setdefault("next", now())   # a timer that is early fires before update() sees it
        out["deadlines"].setdefault(name, deadline)
        timer.stop()
        if len(out["deadlines"]) == 6:
            print("RESULT " + json.dumps(out), flush=True)
            sys.exit(0)
    return cb

FAR = 10**8
restarted = mcrfpy.Timer("restarted", fire("restarted"), FAR)
stopped = mcrfpy.Timer("stopped", fire("stopped"), INTERVAL, start=False)
activated = mcrfpy.Timer("activated", fire("activated"), INTERVAL, start=False)
paused = mcrfpy.Timer("paused", fire("paused"), FAR)

class S(mcrfpy.Scene):
    def update(self, dt):
        if "sim" in out and "next" not in out and now() != out["sim"]:
            out["next"] = now()

def load(timer, deadline):
    began = time.monotonic()
    out["sim"] = now()
    paused.pause()
    out["paused_left"] = paused.remaining
    time.sleep(0.6)
    out["spent"] = (time.monotonic() - began) * 1000
    keep.append(mcrfpy.Timer("once", fire("once"), INTERVAL, once=True))
    keep.append(mcrfpy.Timer("repeating", fire("repeating"), INTERVAL))
    restarted.interval = INTERVAL
    restarted.restart()
    stopped.start()
    activated.active = True
    paused.resume()
    out["resumed_left"] = paused.remaining
    paused.interval = paused.interval - out["resumed_left"] + INTERVAL   # due INTERVAL from here
    out["sim_after"] = now()

mcrfpy.current_scene = S("s839")
keep = [mcrfpy.Timer("load", load, 50, once=True)]
'''

if not os.environ.get("DISPLAY"):
    print("FAIL: needs a display (run under xvfb-run, as the suite does)")
    sys.exit(1)

path = os.path.join(os.getcwd(), "child_839.py")
with open(path, "w") as f:
    f.write(CHILD)
proc = subprocess.run([sys.executable, "--exec", path], capture_output=True, text=True)
os.unlink(path)
lines = [l for l in proc.stdout.splitlines() if l.startswith("RESULT ")]
check(proc.returncode == 0 and len(lines) == 1,
      "the windowed child reported (rc=%r)" % proc.returncode)
if lines:
    r = json.loads(lines[0][len("RESULT "):])
    check(r["sim_after"] == r["sim"], "simulation_time_ms still stands during a frame (#824)")
    earliest, latest = r["sim"] + r["spent"] + 200, r["next"] + 200
    for name in ("once", "repeating", "restarted", "stopped", "activated", "paused"):
        due = r["deadlines"][name]
        check(earliest - 2 <= due <= latest + 2,   # whole-ms clocks on both sides
              "%s: due at %d, in [%.0f, %d]" % (name, due, earliest, latest))
    check(0 <= r["paused_left"] - r["resumed_left"] <= r["next"] - r["sim"] - r["spent"] + 2,
          "a pause during the callback does not use up the interval (%d ms left, then %d)"
          % (r["paused_left"], r["resumed_left"]))
else:
    print(proc.stdout[-1500:], proc.stderr[-1500:])

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
