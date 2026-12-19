"""Benchmark: TextArea(log=True), the scrollback (#730, plan-730 §3.5).

Reports:
  write       lines/s of TextArea.write() for 100,000 coloured log lines (SGR colour and bold,
              Python's traceback colours), in batches of 100 lines; parsing only.
  frame       per frame: one new line, then a render (the visible rows repaint).
  resize      one width change of the full 100k-line history (libghostty-vt reflows it), then a
              render.
  scroll      per frame: the view scrolled back one wheel notch (3 rows), then a render.

Usage:
  cd build && xvfb-run -a -s "-noreset" ./mcrogueface --headless --exec ../tests/benchmarks/textarea_log_bench.py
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

LINES = 100_000
FRAMES = 30
_TMP = tempfile.mkdtemp(prefix="mcrf_talbench_")
atexit.register(shutil.rmtree, _TMP, True)
SHOT = os.path.join(_TMP, "f.png")


def line(i):
    k = i % 4
    if k == 0:
        return f'  File \x1b[35m"<console>"\x1b[0m, line \x1b[35m{i}\x1b[0m, in \x1b[35m<module>\x1b[0m\n'
    if k == 1:
        return f"\x1b[1;35mZeroDivisionError\x1b[0m: \x1b[35mdivision by zero ({i})\x1b[0m\n"
    if k == 2:
        return f">>> print({i} * 2)\n"
    return f"{i * 2}  \x1b[32mok\x1b[0m \x1b[1mbold\x1b[0m plain text to fill the line a little more\n"


def frame():
    automation.screenshot(SHOT)


def ms(samples):
    return f"min {min(samples):7.2f} ms  median {statistics.median(samples):7.2f} ms"


def main():
    sc = mcrfpy.Scene("textarea_log_bench")
    mcrfpy.current_scene = sc
    ta = mcrfpy.TextArea(log=True, pos=(0, 0), size=(1000, 700), scrollback=LINES + 1000)
    sc.children.append(ta)
    batch = 100
    chunks = ["".join(line(i) for i in range(s, s + batch)) for s in range(0, LINES, batch)]
    t0 = time.perf_counter()
    for c in chunks:
        ta.write(c)
    dt = time.perf_counter() - t0
    print(f"write    {LINES / dt:12.0f} lines/s  ({dt:.2f} s for {LINES} lines)")

    frame()
    samples = []
    for i in range(FRAMES):
        t = time.perf_counter()
        ta.write(line(i))
        frame()
        samples.append((time.perf_counter() - t) * 1000)
    print(f"frame    {ms(samples)}  (one line + render, incl. PNG save)")

    samples = []
    for w in (900, 1000, 800, 1000):
        t = time.perf_counter()
        ta.w = w
        frame()
        samples.append((time.perf_counter() - t) * 1000)
    print(f"resize   {ms(samples)}  (reflow of {LINES} lines + render)")

    samples = []
    for i in range(FRAMES):
        t = time.perf_counter()
        ta.scroll = ta.scroll + 3
        frame()
        samples.append((time.perf_counter() - t) * 1000)
    print(f"scroll   {ms(samples)}  (3 rows + render)")


if __name__ == "__main__":
    main()
    sys.exit(0)
