#!/usr/bin/env python3
"""
Regression test for issue #329: grid.entities[i] must be O(1), not O(n).

UIEntityCollection previously wrapped std::list and did std::advance() from
begin() on every indexed access, making grid.entities[i] O(n) and a full
"for i in range(len(e)): e[i]" loop O(n^2). After switching the backing
container to std::vector, indexed access is O(1).

This test builds a large entity collection and compares the cost of the last index with
that of the first. Both are measured by the same clock, this thread's own CPU time, in
alternating rounds, and the cheapest round of each counts: time the machine gives to other
processes is in neither (#833). A list walks N nodes to the last element, which costs far
more than the access itself; a vector's two costs are equal.
"""

import mcrfpy
import sys
import time

N = 20000
ACCESSES = 200
ROUNDS = 25
# The list made the last index ~1000 times the first's cost at this N. Equal costs within any
# measurement noise are nowhere near this.
MAX_RATIO = 10


def cpu_cost(entities, index):
    start = time.thread_time_ns()
    for _ in range(ACCESSES):
        entities[index]
    return time.thread_time_ns() - start


def main():
    scene = mcrfpy.Scene("issue_329_perf")
    grid = mcrfpy.Grid(grid_size=(200, 200), pos=(0, 0), size=(400, 400))
    scene.children.append(grid)
    entities = grid.entities

    for i in range(N):
        entities.append(mcrfpy.Entity((i % 200, (i // 200) % 200)))

    assert len(entities) == N, "expected %d entities, got %d" % (N, len(entities))

    total = sum(1 for i in range(N) if entities[i] is not None)
    assert total == N, "expected to visit %d entities, visited %d" % (N, total)

    first, last = [], []
    for _ in range(ROUNDS):
        first.append(cpu_cost(entities, 0))
        last.append(cpu_cost(entities, N - 1))
    ratio = min(last) / max(min(first), 1)
    print("%d accesses: first index %.1f us, last index %.1f us (ratio %.2f)"
          % (ACCESSES, min(first) / 1000, min(last) / 1000, ratio))
    if ratio > MAX_RATIO:
        print("FAIL: the last of %d entities costs %.0f times the first -- indexed access is not O(1)"
              % (N, ratio))
        return False

    print("PASS")
    return True


if __name__ == "__main__":
    ok = main()
    sys.exit(0 if ok else 1)
