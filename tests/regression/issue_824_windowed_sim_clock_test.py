"""
Regression test for #824 -- simulation_time_ms stayed 0 in windowed play, and windowed
timers ran on the wall clock (`runtime`) while headless timers ran on simulation_time_ms.

There is one simulation clock now. A windowed frame advances it by the frame's dt (the
same dt Scene.update(dt) receives); headless, step()/advance() advance it by the dt they
are given. Timers, their `runtime` argument and Timer.remaining read that one clock.

Two halves:
  * a windowed child (needs a display, as the suite has): after N frames
    simulation_time_ms > 0 and equals the summed Scene.update dt (to the millisecond);
    every Timer callback's runtime argument is a deadline on that clock.
  * this process (headless): step() still moves the clock by exactly its dt.
"""

import json
import os
import subprocess
import sys
import tempfile

import mcrfpy

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


CHILD = r'''
import json, sys
import mcrfpy

FRAMES = 40
INTERVAL = 30
frames = []      # (summed dt in ms, simulation_time_ms) seen in each Scene.update
fires = []       # (runtime argument, simulation_time_ms) seen in each Timer callback
start = {}

class Sim(mcrfpy.Scene):
    def update(self, dt):
        if "sim0" not in start:
            # the clock as the first frame found it, minus this frame's own dt
            start["sum"] = 0.0
            start["sim0"] = mcrfpy.metrics.simulation_time_ms
        start["sum"] += dt * 1000.0
        frames.append((start["sum"], mcrfpy.metrics.simulation_time_ms))
        if len(frames) == FRAMES:
            print("RESULT " + json.dumps({"frames": frames, "fires": fires,
                                          "sim0": start["sim0"],
                                          "runtime": mcrfpy.metrics.runtime}))
            sys.stdout.flush()
            sys.exit(0)

def tick(timer, runtime):
    fires.append((runtime, mcrfpy.metrics.simulation_time_ms))

before = mcrfpy.metrics.simulation_time_ms
mcrfpy.current_scene = Sim("sim824")
t = mcrfpy.Timer("t824", tick, INTERVAL)
if before != 0:
    print("RESULT " + json.dumps({"error": "clock moved before the first frame: %d" % before}))
    sys.exit(0)
'''


# --- windowed child ---
if not os.environ.get("DISPLAY"):
    check(False, "the windowed half needs a display (run under xvfb-run, as the suite does)")
else:
    with tempfile.TemporaryDirectory() as tmp:
        child = os.path.join(tmp, "child_824.py")
        with open(child, "w") as f:
            f.write(CHILD)
        try:
            proc = subprocess.run([sys.executable, "--exec", child], capture_output=True,
                                  text=True, timeout=60, cwd=os.getcwd())
        except subprocess.TimeoutExpired:
            proc = None
            check(False, "windowed child did not finish its frames")
    if proc is not None:
        lines = [l for l in proc.stdout.splitlines() if l.startswith("RESULT ")]
        check(proc.returncode == 0 and len(lines) == 1,
              "windowed child ran (rc=%r, stderr=%r)" % (proc.returncode, proc.stderr[-800:]))
        if lines:
            r = json.loads(lines[0][len("RESULT "):])
            check("error" not in r, "windowed child: %s" % r.get("error", "no error"))
            frames, fires = r.get("frames", []), r.get("fires", [])
            if frames:
                total_dt, sim = frames[-1]
                check(sim > 0, "after %d windowed frames simulation_time_ms > 0 (%d)"
                      % (len(frames), sim))
                # The clock carries the sub-millisecond remainder, so at every frame it is
                # the summed dt truncated to whole ms: within 1 ms, never ahead.
                worst = max(abs(s - d) for d, s in frames)
                check(all(-1e-6 <= d - s < 1.0 + 1e-6 for d, s in frames),
                      "at every frame simulation_time_ms == summed Scene.update dt "
                      "(worst |diff| %.3f ms; last %d vs %.3f)" % (worst, sim, total_dt))
                check(r["sim0"] == int(frames[0][0]),
                      "the first frame's clock is that frame's own dt (%r vs %r)"
                      % (r["sim0"], frames[0][0]))
                check(all(b[1] >= a[1] for a, b in zip(frames, frames[1:])),
                      "simulation_time_ms never runs backwards")
            check(len(fires) >= 3, "the 30 ms timer fired on the windowed clock (%d fires)"
                  % len(fires))
            # A timer's runtime argument is its deadline on the simulation clock: k * interval
            # (phase kept, #397), at or before the clock that fired it, and less than one
            # interval behind it for the last firing of a frame.
            check(all(rt == 30 * (i + 1) for i, (rt, _) in enumerate(fires)),
                  "the timer's runtime arguments are its deadlines 30, 60, ... (%r)"
                  % [rt for rt, _ in fires][:8])
            check(all(rt <= now for rt, now in fires),
                  "every runtime argument is at or before simulation_time_ms at the call")
            last_of_frame = [f for i, f in enumerate(fires)
                             if i + 1 == len(fires) or fires[i + 1][1] != f[1]]
            check(all(now - rt < 30 for rt, now in last_of_frame),
                  "a frame's last firing is less than one interval behind the clock")

# --- headless: step() unchanged ---
t0 = mcrfpy.metrics.simulation_time_ms
mcrfpy.step(0.25)
check(mcrfpy.metrics.simulation_time_ms - t0 == 250,
      "headless step(0.25) moves simulation_time_ms by exactly 250")
seen = []
mcrfpy.Timer("h824", lambda t, rt: seen.append(rt), 100)
base = mcrfpy.metrics.simulation_time_ms
mcrfpy.advance(300)
check(seen == [base + 100, base + 200, base + 300],
      "headless timer runtime arguments are simulation_time_ms deadlines (%r)" % seen)

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
