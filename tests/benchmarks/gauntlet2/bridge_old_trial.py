"""Run ONE trial of the old Gauntlet, unmodified, and write its result (#781 bridge).

Started by bridge.py inside the engine (windowed, Xvfb):
    G2_OLD_TREE=<copy of tests/benchmarks/gauntlet> G2_OLD_TRIAL=<trial key>
    G2_OLD_OUT=<result.json> [G2_OLD_SMOKE=1] ./mcrogueface /abs/bridge_old_trial.py

The old Gauntlet's own code does the work: gauntlet_main.Gauntlet.enter_trial(idx,
ramp=True) with its HUD, timers and RampController. Only the end is different: instead of
moving to the next trial (and writing baseline/gauntlet/latest.json in its tree), the
finished ramp's result is written to G2_OLD_OUT and the process exits. Nothing in the
repository is written. The tree is a copy made by bridge.py, so even its own writes land
outside the repo.

G2_OLD_SMOKE=1 shortens the old ramp's settle/hold to 100/200 ms and caps it at 3 steps
(proves the leg runs; its numbers mean nothing).
"""
import json
import os
import sys
import traceback

TREE = os.environ["G2_OLD_TREE"]
TRIAL = os.environ["G2_OLD_TRIAL"]
OUT = os.environ["G2_OLD_OUT"]
SMOKE = os.environ.get("G2_OLD_SMOKE") == "1"
sys.path.insert(0, TREE)

import mcrfpy  # noqa: E402


def write(obj, code):
    with open(OUT + ".tmp", "w") as f:
        json.dump(obj, f, indent=1)
    os.replace(OUT + ".tmp", OUT)
    if code:
        sys.exit(code)
    mcrfpy.exit()


try:
    import gauntlet_main  # noqa: E402
    import scoring  # noqa: E402

    gauntlet_main.disable_vsync()
    win = mcrfpy.window
    readback = {"vsync": bool(win.vsync), "framerate_limit": int(win.framerate_limit),
                "resolution": [int(win.resolution[0]), int(win.resolution[1])]}
    if readback["vsync"] or readback["framerate_limit"] != 0:
        write({"status": "error", "error": "vsync/frame limit did not turn off: %r" % readback}, 1)

    if SMOKE:
        _orig = scoring.RampController.__init__

        def _short(self, *a, **kw):
            kw.update(settle_ms=100, hold_ms=200, max_steps=3)
            _orig(self, *a, **kw)
        scoring.RampController.__init__ = _short
        gauntlet_main.RampController = scoring.RampController

    app = gauntlet_main.Gauntlet(autorun=False)
    keys = [t.key for t in app.trials]
    if TRIAL not in keys:
        write({"status": "error", "error": "no trial %r (have %r)" % (TRIAL, keys)}, 1)

    def finished():
        r = app.ramp
        write({"status": "ok", "trial": TRIAL, "result": r.result, "stop_reason": r.stop_reason,
               "steps": r.k, "smoke": SMOKE, "window_readback": readback,
               "engine": {"version": getattr(mcrfpy, "__version__", None), "python": sys.version.split()[0]},
               "current_frame": mcrfpy.get_metrics().get("current_frame")}, 0)

    app._ramp_finished = finished
    app.install_timers()
    app.enter_trial(keys.index(TRIAL), ramp=True)
except SystemExit:
    raise
except BaseException as ex:
    write({"status": "error", "error": "%s: %s" % (type(ex).__name__, ex), "traceback": traceback.format_exc()}, 1)
