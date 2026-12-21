"""Capacity search for Gauntlet 2 (#781): bracket by doubling, bisect to 2%, confirm 2 of 3.

Pure Python, no mcrfpy. `capacity_search()` is a generator: it yields the next probe as
(n, phase) and is sent back whether that probe PASSED (P95 frame time within budget, or
whatever criterion the caller measures). Its return value (StopIteration.value) is the result.
The engine harness drives it one measuring window at a time; tests drive it with a fake
measurer (tests/unit/gauntlet2_search_test.py).

  bracket  start at n0; double while probes pass (up to max_n); halve while they fail
           (down to min_n). The last pass and the first fail bracket N*.
  bisect   integer midpoints until hi - lo <= tol * lo (or adjacent).
  confirm  measure the candidate `confirm` times; it holds if `need` of them pass. If not,
           step down by tol (at least 1) and confirm again.
  above    one informational probe at ceil(N* x (1 + tol)); its result does not move N*.

Result: {"n_star", "interval": [lo, hi], "bound": "budget" | "cap" | "floor",
         "probes": [[n, phase, passed], ...]}.
  bound "cap":   max_n passed, so N* >= max_n is a lower bound (memory / sanity cap).
  bound "floor": even min_n failed; N* = 0.
"""
import math


def capacity_search(n0, max_n, tol=0.02, confirm=3, need=2, min_n=1, max_probes=80):
    if not (min_n >= 1 and min_n <= n0 <= max_n):
        raise ValueError("need 1 <= min_n <= n0 <= max_n (got %r, %r, %r)" % (min_n, n0, max_n))
    probes = []

    def probe(n, phase):
        if len(probes) >= max_probes:
            raise RuntimeError("capacity search exceeded %d probes" % max_probes)
        passed = yield (n, phase)
        probes.append([n, phase, bool(passed)])
        return bool(passed)

    def result(n_star, lo, hi, bound):
        return {"n_star": n_star, "interval": [lo, hi], "bound": bound, "probes": probes,
                "tol": tol, "confirm": [confirm, need]}

    # -- bracket ---------------------------------------------------------------
    n = n0
    if (yield from probe(n, "bracket")):
        lo = n
        while True:
            if lo >= max_n:
                return result(max_n, max_n, None, "cap")
            nxt = min(lo * 2, max_n)
            if (yield from probe(nxt, "bracket")):
                lo = nxt
            else:
                hi = nxt
                break
    else:
        hi = n
        while True:
            if hi <= min_n:
                return result(0, 0, min_n, "floor")
            nxt = max(min_n, hi // 2)
            if (yield from probe(nxt, "bracket")):
                lo = nxt
                break
            hi = nxt

    # -- bisect ----------------------------------------------------------------
    while hi - lo > 1 and hi - lo > tol * lo:
        mid = (lo + hi) // 2
        if (yield from probe(mid, "bisect")):
            lo = mid
        else:
            hi = mid

    # -- confirm ---------------------------------------------------------------
    cand = lo
    while True:
        passes = 0
        fails = 0
        for _ in range(confirm):
            if (yield from probe(cand, "confirm")):
                passes += 1
            else:
                fails += 1
            if passes >= need or fails > confirm - need:
                break
        if passes >= need:
            break
        hi = cand
        cand = min(cand - 1, int(math.floor(cand * (1.0 - tol))))
        if cand < min_n:
            return result(0, 0, hi, "floor")

    above = max(cand + 1, int(math.ceil(cand * (1.0 + tol))))
    if above <= max_n:
        yield from probe(above, "above")
    return result(cand, cand, hi, "budget")


def run_search(measure, **kw):
    """Drive capacity_search with a synchronous measure(n, phase) -> bool."""
    gen = capacity_search(**kw)
    req = next(gen)
    while True:
        try:
            req = gen.send(measure(*req))
        except StopIteration as stop:
            return stop.value


def gauntlet_level(n_star, base_load, growth):
    """The old Gauntlet's level for N*: the largest k with round(base * growth**k) <= N*.

    Returns (k, load_at_k), or (None, 0) if even the base load is above N* (the old
    Gauntlet scored that trial 0)."""
    if n_star < int(round(base_load)):
        return None, 0
    k = 0
    while int(round(base_load * growth ** (k + 1))) <= n_star:
        k += 1
    return k, int(round(base_load * growth ** k))
