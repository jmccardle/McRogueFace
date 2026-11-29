"""Scenario driver for issue_568_capture_in_callback_test.py (underscore: not a test).

Run by the engine, headless or windowed, with env OUT_568 (a directory). Inside ONE timer
callback it takes several captures with a change between each, then prints
"RESULT <repr of a dict>" and exits 0. Windowed, the callback runs inside a later frame of
the real loop; headless, inside a step().
"""
import os
import sys

import mcrfpy
from mcrfpy import automation

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _png  # noqa: E402

OUT = os.environ["OUT_568"]
HEADLESS = mcrfpy.config.headless
COLOURS = [(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0)]
_n = [0]


def shot(via):
    path = os.path.join(OUT, "s%d.png" % _n[0])
    _n[0] += 1
    if via == "window":
        assert mcrfpy.Window.get().screenshot(path) is None
    else:
        assert automation.screenshot(path) is True
    w, h, ch, px = _png.read_png(path, 101, 101)
    i = (100 * w + 100) * ch
    with open(path, "rb") as f:
        return tuple(px[i:i + 3]), path, f.read()


scene = mcrfpy.Scene("s568")
frame = mcrfpy.Frame(pos=(50, 50), size=(200, 200), fill_color=mcrfpy.Color(*COLOURS[0]))
scene.children.append(frame)
scene.activate()


def captures():
    """In-callback: shoot, change, shoot, ... alternating the two screenshot APIs."""
    got = []
    for k, colour in enumerate(COLOURS):
        frame.fill_color = mcrfpy.Color(*colour)
        px, path, data = shot("window" if k % 2 else "automation")
        got.append((px, path, data))
    pxs = [g[0] for g in got]
    distinct = len({g[2] for g in got}) == len(got)
    return pxs, distinct, got[0][1]


def finish(**kv):
    print("RESULT " + repr(kv))
    sys.stdout.flush()
    sys.exit(0)


# A capture outside a frame first, so later captures are not the engine's first ever.
shot("automation")

state = {}


def cb(timer, rt):
    if state:
        return
    timer.stop()
    pxs, distinct, first = captures()
    state["done"] = True
    finish(pxs=pxs, distinct=distinct, first=first,
           size=list(mcrfpy.Window.get().resolution) if not HEADLESS else None)


if HEADLESS:
    mcrfpy.step(0.016)      # a step between the outside shot and the callback's frame
    mcrfpy.Timer("cb", cb, 50)
    mcrfpy.step(0.1)
    raise AssertionError("timer did not fire")
else:
    start = mcrfpy.get_metrics()["current_frame"]

    def gate(timer, rt):
        if mcrfpy.get_metrics()["current_frame"] >= start + 3:
            cb(timer, rt)
    mcrfpy.Timer("cb", gate, 1)
