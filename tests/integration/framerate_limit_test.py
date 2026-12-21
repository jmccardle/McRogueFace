"""#731 T2: mcrfpy.window.framerate_limit is honoured on the windowed present path.

SFML limits frames in Window::display(); SDL has no limiter, so the SDL3 backend sleeps after
the swap until 1/limit since the previous present (plan-731 section 7.1). This measures it in a
windowed child on the test's display, vsync off (the display may refuse it anyway, and a
granted vsync would cap the unlimited rate):

  * framerate_limit = 30: between 20 and 33 frames per second over 2 s. The upper bound is the
    limiter (a missing one runs this scene at hundreds of frames per second); the lower bound
    only says the loop keeps running, and is wide so that a loaded machine does not fail it;
  * framerate_limit = 0 (unlimited): more than 60, and more than 1.8 times the limited rate;
  * framerate_limit = 15 after that: between 10 and 17 (the limit applies to a running window,
    not only at creation).

A frame is one call of the scene's update() (once per frame, in doFrame). Wall-clock time is
time.perf_counter() in the child. The child exits by itself; the timeout is a hang detector.
"""
import ast
import os
import subprocess
import sys

DETECTOR_TIMEOUT = 60 * float(os.environ.get("MCRF_TIMEOUT_MULTIPLIER", "1"))

if not os.environ.get("DISPLAY") and not os.environ.get("WAYLAND_DISPLAY"):
    print("FAIL: needs a display for a windowed child (run under xvfb-run or run_tests.py -j)")
    sys.exit(1)

CHILD = r'''
import mcrfpy, sys, time
W = mcrfpy.window
W.vsync = False
mcrfpy.set_dev_console(False)

# (phase, limit, seconds to measure); each phase first lets 0.3 s pass to settle.
PHASES = [("limit30", 30, 2.0), ("unlimited", 0, 1.0), ("limit15", 15, 2.0)]
SETTLE = 0.3
results = {}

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
        name, limit, secs = PHASES[self.phase]
        W.framerate_limit = limit
        self.start = time.perf_counter()
        self.frames = 0
        self.t0 = None

    def update(self, dt):
        now = time.perf_counter()
        name, limit, secs = PHASES[self.phase]
        if self.t0 is None:
            if now - self.start >= SETTLE:
                self.t0 = now
                self.frames = 0
            return
        self.frames += 1
        if now - self.t0 >= secs:
            results[name] = (self.frames / (now - self.t0), W.framerate_limit)
            self.next_phase()

scene = Counter()
scene.children.append(mcrfpy.Frame(pos=(10, 10), size=(100, 100), fill_color=(200, 80, 80)))
mcrfpy.current_scene = scene
'''

env = dict(os.environ)
env.setdefault("ALSOFT_DRIVERS", "null")
env.setdefault("SDL_AUDIO_DRIVER", "dummy")
scratch = os.getcwd()
path = os.path.join(scratch, "framerate_limit_child.py")
with open(path, "w") as fh:
    fh.write(CHILD)
try:
    r = subprocess.run([sys.executable, path], capture_output=True, text=True,
                       timeout=DETECTOR_TIMEOUT, env=env, cwd=scratch, stdin=subprocess.DEVNULL)
except subprocess.TimeoutExpired:
    print("FAIL: the windowed child hung")
    sys.exit(1)
finally:
    os.unlink(path)

lines = [l for l in r.stdout.splitlines() if l.startswith("RESULT ")]
if r.returncode != 0 or len(lines) != 1:
    print("FAIL: child rc=%d\n--- stdout:\n%s\n--- stderr:\n%s" % (
        r.returncode, r.stdout[-800:], r.stderr[-1200:]))
    sys.exit(1)
res = ast.literal_eval(lines[0][len("RESULT "):])
print("measured:", {k: (round(v[0], 1), v[1]) for k, v in res.items()})

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


f30, l30 = res["limit30"]
f0, l0 = res["unlimited"]
f15, l15 = res["limit15"]
check((l30, l0, l15) == (30, 0, 15), "framerate_limit reads back what was set (%r)" % ((l30, l0, l15),))
check(20 <= f30 <= 33, "limit 30: %.1f fps in [20, 33]" % f30)
check(f0 > 60 and f0 > 1.8 * f30, "unlimited: %.1f fps > 60 and > 1.8 x %.1f" % (f0, f30))
check(10 <= f15 <= 17, "limit 15 set on the running window: %.1f fps in [10, 17]" % f15)

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
