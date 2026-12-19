"""Benchmark: TextArea(log=False), the editor (#730, plan-730 §3.3, §3.5).

Reports:
  set text    TextArea.text = a 10,000-line document (layout of every line), then a render.
  type        per frame: one typed character (an automation key press + its text), then a render.
              Only the edited row repaints.
  page        per frame: PageDown (the caret moves a page, every visible row repaints), then a render.
  resize      a width change (the soft wrap of all 10,000 lines is redone), then a render.

Frame times include the PNG save of automation.screenshot() (the only way to render headless).

Usage:
  cd build && xvfb-run -a -s "-noreset" ./mcrogueface --headless --exec ../tests/benchmarks/textarea_edit_bench.py
"""
import atexit
import os
import shutil
import statistics
import sys
import tempfile
import time

import mcrfpy
from mcrfpy import automation

LINES = 10_000
FRAMES = 30
_TMP = tempfile.mkdtemp(prefix="mcrf_taebench_")
atexit.register(shutil.rmtree, _TMP, True)
SHOT = os.path.join(_TMP, "f.png")


def frame():
    automation.screenshot(SHOT)


def ms(samples):
    return f"min {min(samples):7.2f} ms  median {statistics.median(samples):7.2f} ms"


def main():
    sc = mcrfpy.Scene("textarea_edit_bench")
    mcrfpy.current_scene = sc
    ta = mcrfpy.TextArea(pos=(0, 0), size=(1000, 700))
    sc.children.append(ta)
    doc = "\n".join(f"def function_{i}(a, b):  # a comment long enough to wrap now and then, sometimes {i}"
                    for i in range(LINES))
    t = time.perf_counter()
    ta.text = doc
    frame()
    print(f"set text {(time.perf_counter() - t) * 1000:8.2f} ms  ({LINES} lines + render)")

    automation.click((50, 50))
    frame()
    samples = []
    for i in range(FRAMES):
        t = time.perf_counter()
        automation.typewrite("x")
        frame()
        samples.append((time.perf_counter() - t) * 1000)
    print(f"type     {ms(samples)}  (one character + render)")

    samples = []
    for i in range(FRAMES):
        t = time.perf_counter()
        automation.keyDown("pagedown")
        automation.keyUp("pagedown")
        frame()
        samples.append((time.perf_counter() - t) * 1000)
    print(f"page     {ms(samples)}  (PageDown + render)")

    samples = []
    for w in (900, 1000, 800, 1000):
        t = time.perf_counter()
        ta.w = w
        frame()
        samples.append((time.perf_counter() - t) * 1000)
    print(f"resize   {ms(samples)}  (re-wrap of {LINES} lines + render)")


if __name__ == "__main__":
    main()
    sys.exit(0)
