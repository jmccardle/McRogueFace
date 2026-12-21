"""Gauntlet 2 engine entry point (#781). Started by runner.py, one process per job:

    G2_JOB=/path/job.json ./mcrogueface /abs/path/engine_main.py

windowed (a real display or Xvfb; never headless: headless frames do not render). The job
file says what to run and where to write the result. Fails (exit 1, with a result file
saying why) if the window cannot be set up as the suite requires: 1280x720, vsync off,
no frame limit, all read back.
"""
import json
import os
import sys
import traceback

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

import mcrfpy

import harness

JOB = json.load(open(os.environ["G2_JOB"]))


def _die(msg):
    res = {"job": {k: v for k, v in JOB.items() if k != "suite_doc"}, "status": "error", "error": msg}
    with open(JOB["out"], "w") as f:
        json.dump(res, f, indent=1)
    sys.stderr.write("[g2] FAIL: %s\n" % msg)
    sys.exit(1)


def _pair(v):
    return (int(round(v[0])), int(round(v[1])))


def configure_window():
    """Disable vsync and the frame limit the way the old Gauntlet does (disable_vsync), set
    the size, then read every setting back. Unlike disable_vsync(), a failure is fatal."""
    win = mcrfpy.window
    want = (harness.WIDTH, harness.HEIGHT)
    try:
        win.resolution = want
        win.game_resolution = want
        win.vsync = False
        win.framerate_limit = 0
    except Exception as ex:
        _die("window setup raised %s: %s" % (type(ex).__name__, ex))
    got = {
        "resolution": _pair(win.resolution),
        "game_resolution": _pair(win.game_resolution),
        "vsync": bool(win.vsync),
        "framerate_limit": int(win.framerate_limit),
    }
    if got["resolution"] != want or got["game_resolution"] != want:
        _die("window size did not take: %r" % (got,))
    if got["vsync"] or got["framerate_limit"] != 0:
        _die("vsync/frame limit did not turn off: %r" % (got,))
    return got


class BenchScene(mcrfpy.Scene):
    """The frame hook: GameEngine calls a Python Scene subclass's update(dt) once per frame."""

    def update(self, dt):
        H.on_update(dt)


try:
    WIN = configure_window()
    SCENE = BenchScene("gauntlet2")
    H = harness.Harness(JOB, SCENE)
    H.result["window_readback"] = WIN
    H.result["engine"] = {
        "version": getattr(mcrfpy, "__version__", None),
        "python": sys.version.split()[0],
    }
    mcrfpy.current_scene = SCENE
except SystemExit:
    raise
except BaseException as ex:
    _die("startup: %s: %s\n%s" % (type(ex).__name__, ex, traceback.format_exc()))
