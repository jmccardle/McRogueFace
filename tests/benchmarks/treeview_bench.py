"""Benchmark: TreeView over 100,000 TreeNodes, 10,000 rows expanded (#730, plan-730 §1.6).

Tree: 1,000 top-level nodes with 100 children each (101,000 nodes); 100 of the top-level nodes
are expanded, so the flattened list has 11,000 rows.

Reports:
  build       making the 101,000 TreeNodes in Python (not the widget: for scale).
  expand      expanding 100 nodes, then the first render (one flatten of 11,000 rows).
  scroll      per frame: the wheel scrolls three rows, then a render (every visible row repaints,
              no flatten).
  select      per frame: Down moves the selection, then a render (two rows repaint).
  edit        per frame: one node's text changes, then a render (a flatten: a change in the view's
              tree moves its generation).
  baseline    per frame: a render with nothing changed (what every frame costs anyway).
  flatten     one node's text changes, then visible_rows (the flatten alone, no render).
  other       a node of ANOTHER view's small tree changes, then the big view's visible_rows (it must
              not flatten: each tree has its own generation, #730 review). Compare with flatten.
  detached    a node removed from the big tree changes, then its visible_rows (no flatten either).

Frame times include the PNG save of automation.screenshot() (the only way to render headless);
`baseline` is that cost with the tree idle.

Usage:
  cd build && xvfb-run -a -s "-noreset" ./mcrogueface --headless --exec ../tests/benchmarks/treeview_bench.py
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

TOP = 1_000
CHILDREN = 100
EXPANDED = 100
FRAMES = 30
_TMP = tempfile.mkdtemp(prefix="mcrf_tvbench_")
atexit.register(shutil.rmtree, _TMP, True)
SHOT = os.path.join(_TMP, "f.png")


def frame():
    automation.screenshot(SHOT)


def ms(samples):
    return f"min {min(samples):7.2f} ms  median {statistics.median(samples):7.2f} ms"


def per_frame(action):
    samples = []
    for _ in range(FRAMES):
        t = time.perf_counter()
        action()
        frame()
        samples.append((time.perf_counter() - t) * 1000)
    return samples


def main():
    sc = mcrfpy.Scene("treeview_bench")
    mcrfpy.current_scene = sc
    TN = mcrfpy.TreeNode
    t = time.perf_counter()
    tops = [TN(f"node {i}", detail=f"{CHILDREN} children",
               children=[TN(f"child {i}.{j}", checked=(j % 2 == 0)) for j in range(CHILDREN)])
            for i in range(TOP)]
    root = TN("root", children=tops)
    print(f"build    {(time.perf_counter() - t) * 1000:8.2f} ms  ({TOP * (CHILDREN + 1) + 1} TreeNodes)")

    tv = mcrfpy.TreeView(pos=(0, 0), size=(600, 700), root=root)
    sc.children.append(tv)
    frame()
    t = time.perf_counter()
    for i in range(0, TOP, TOP // EXPANDED):
        tv.expand(tops[i])
    frame()
    rows = tv.visible_rows
    print(f"expand   {(time.perf_counter() - t) * 1000:8.2f} ms  ({EXPANDED} nodes, {rows} rows, + render)")
    assert rows == TOP + EXPANDED * CHILDREN, rows

    print(f"baseline {ms(per_frame(lambda: None))}  (render, nothing changed)")
    print(f"scroll   {ms(per_frame(lambda: automation.scroll(-1, (300, 300))))}  (wheel: 3 rows + render)")
    automation.click((40, 10))
    print(f"select   {ms(per_frame(lambda: (automation.keyDown('down'), automation.keyUp('down'))))}  (Down + render)")
    counter = [0]

    def edit():
        counter[0] += 1
        tops[0].text = f"node 0 ({counter[0]})"

    print(f"edit     {ms(per_frame(edit))}  (one node's text + flatten of {rows} rows + render)")
    samples = []
    for _ in range(FRAMES):
        edit()
        t = time.perf_counter()
        tv.visible_rows
        samples.append((time.perf_counter() - t) * 1000)
    print(f"flatten  {ms(samples)}  ({rows} rows, no render)")

    small = TN("small", children=[TN("s0"), TN("s1")])
    tv2 = mcrfpy.TreeView(pos=(620, 0), size=(200, 100), root=small)
    sc.children.append(tv2)

    def edit_other():
        counter[0] += 1
        small.children[0].text = f"s0 ({counter[0]})"

    def sync_after(action):
        out = []
        for _ in range(FRAMES):
            action()
            t = time.perf_counter()
            tv.visible_rows
            out.append((time.perf_counter() - t) * 1000)
        return out

    print(f"other    {ms(sync_after(edit_other))}  (another tree's node, then the big view's sync)")
    gone = tops[1].children[0]
    tops[1].children.remove(gone)
    frame()

    def edit_detached():
        counter[0] += 1
        gone.text = f"gone ({counter[0]})"

    print(f"detached {ms(sync_after(edit_detached))}  (a node no longer in the tree, then its sync)")


if __name__ == "__main__":
    main()
    sys.exit(0)
