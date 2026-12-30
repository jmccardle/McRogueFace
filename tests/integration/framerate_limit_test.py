"""#731 T2: mcrfpy.window.framerate_limit is honoured on the windowed present path.

SFML limits frames in Window::display(); SDL has no limiter, so the SDL3 backend sleeps after
the swap until 1/limit since the previous present (plan-731 section 7.1). This measures it in a
windowed child on the test's display, vsync off (the display may refuse it anyway, and a
granted vsync would cap the unlimited rate):

  * a limit is a floor on frame times: N frames take at least N/limit seconds. A slow machine
    only makes them longer, so this cannot fail for being slow, and a missing limiter (hundreds
    of frames per second) fails it at once;
  * the limiter does not sleep longer than that: the run goes on until five frames in a row came
    within a quarter of the limit's pace;
  * framerate_limit = 0 (unlimited): the run goes on until ten frames came in half the time the
    limit of 30 would have taken for them;
  * framerate_limit = 15 after that: as 30 (the limit applies to a running window, not only at
    creation).

"The run goes on until" ends with what it waited for or after GIVE_UP seconds, which is a hang
detector (tests/README.md), not a speed. A frame is one call of the scene's update() (once per
frame, in doFrame), timed by time.perf_counter() in the child.
"""
import ast
import os
import subprocess
import sys


if not os.environ.get("DISPLAY") and not os.environ.get("WAYLAND_DISPLAY"):
    print("FAIL: needs a display for a windowed child (run under xvfb-run or run_tests.py -j)")
    sys.exit(1)

CHILD = r'''
import mcrfpy, sys, time
W = mcrfpy.window
W.vsync = False
mcrfpy.set_dev_console(False)

PHASES = [("limit30", 30), ("unlimited", 0), ("limit15", 15)]
SETTLE = 5          # frames, after a change of the limit
FRAMES = 40         # at least this many are timed in a limited phase
GIVE_UP = 300
results = {}

def fastest(times, n):
    """The shortest time any n consecutive frames took."""
    return min((b - a for a, b in zip(times, times[n:])), default=float("inf"))

def slack(times, skip=10):
    """Seconds per frame over the whole run, from whichever of the first frames gives the most:
    update() may run late for one frame, which shortens the times counted from it."""
    return max((times[-1] - t) / (len(times) - 1 - i) for i, t in enumerate(times[:skip]))

class Counter(mcrfpy.Scene):
    def __init__(self):
        super().__init__("t2")
        self.phase = -1
        self.next_phase()

    def next_phase(self):
        self.phase += 1
        if self.phase == len(PHASES):
            print("RESULT " + repr(results), flush=True)
            sys.exit(0)
        W.framerate_limit = PHASES[self.phase][1]
        self.times = []

    def update(self, dt):
        self.times.append(time.perf_counter())
        times = self.times[SETTLE:]
        if len(times) < 11:
            return
        name, limit = PHASES[self.phase]
        if limit:
            reached = len(times) > FRAMES and fastest(times, 5) <= 1.25 * 5 / limit
        else:
            reached = fastest(times, 10) < 0.5 * 10 / 30
        if reached or times[-1] - times[0] > GIVE_UP:
            results[name] = (W.framerate_limit, reached, slack(times), fastest(times, 5))
            self.next_phase()

scene = Counter()
scene.children.append(mcrfpy.Frame(pos=(10, 10), size=(100, 100), fill_color=(200, 80, 80)))
mcrfpy.current_scene = scene
'''

env = dict(os.environ)
env.setdefault("SDL_AUDIO_DRIVER", "dummy")
scratch = os.getcwd()
path = os.path.join(scratch, "framerate_limit_child.py")
with open(path, "w") as fh:
    fh.write(CHILD)
try:
    r = subprocess.run([sys.executable, path], capture_output=True, text=True, env=env, cwd=scratch, stdin=subprocess.DEVNULL)
finally:
    os.unlink(path)

lines = [l for l in r.stdout.splitlines() if l.startswith("RESULT ")]
if r.returncode != 0 or len(lines) != 1:
    print("FAIL: child rc=%d\n--- stdout:\n%s\n--- stderr:\n%s" % (
        r.returncode, r.stdout[-800:], r.stderr[-1200:]))
    sys.exit(1)
res = ast.literal_eval(lines[0][len("RESULT "):])
failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


check([res[k][0] for k in ("limit30", "unlimited", "limit15")] == [30, 0, 15],
      "framerate_limit reads back what was set: %r" % (res,))
check(res["unlimited"][1], "unlimited: ten frames in under half the time limit 30 allows them")
for name, limit in (("limit30", 30), ("limit15", 15)):
    _, reached, per_frame, best5 = res[name]
    check(per_frame >= 0.9 / limit,
          "%s: %.1f ms a frame, at least %.1f" % (name, per_frame * 1000, 900 / limit))
    check(reached, "%s: five frames in %.1f ms, near the limit's %.1f" % (name, best5 * 1000, 5000 / limit))

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
