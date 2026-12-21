"""Gauntlet 2 (#781) capacity search against a fake measurer whose N* is known."""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "benchmarks", "gauntlet2"))
from search import run_search, gauntlet_level, resolution_tol  # noqa: E402

# deterministic: pass iff n <= N_true. N* must be <= N_true and within 2%
for true_n in (1, 7, 60, 61, 100, 999, 4800, 7900, 123457):
    for n0 in (1, 20, 60):
        if n0 > 200000:
            continue
        r = run_search(lambda n, ph: n <= true_n, n0=n0, max_n=200000, tol=0.02)
        if true_n < 1:
            continue
        assert r["bound"] == "budget", r
        assert r["n_star"] <= true_n, (true_n, n0, r["n_star"])
        assert true_n - r["n_star"] <= max(1, 0.02 * r["n_star"]), (true_n, n0, r["n_star"])
        phases = [p[1] for p in r["probes"]]
        assert phases.count("confirm") == 2 and phases[-1] == "above", phases
        assert len(r["probes"]) < 45, len(r["probes"])

# the Gauntlet's own failure: one that dies at 4,000 and one that would hold 7,900 differ now
a = run_search(lambda n, ph: n <= 4000, n0=60, max_n=10 ** 6)["n_star"]
b = run_search(lambda n, ph: n <= 7900, n0=60, max_n=10 ** 6)["n_star"]
assert 3920 <= a <= 4000 and 7742 <= b <= 7900, (a, b)

# cap: everything passes -> lower bound at max_n
r = run_search(lambda n, ph: True, n0=10, max_n=1000)
assert r["bound"] == "cap" and r["n_star"] == 1000, r
# floor: nothing passes
r = run_search(lambda n, ph: False, n0=10, max_n=1000)
assert r["bound"] == "floor" and r["n_star"] == 0, r

# confirm: the bisect lands on 1000, but 1000 passes only once more (1 of 3 when confirmed,
# then 0 of 2 when the above probe retries it) -> N* steps down 2% to 980 and stays
seen = {}


def flaky(n, phase):
    if n > 1000:
        return False
    if n == 1000 and phase in ("confirm", "above"):
        seen[n] = seen.get(n, 0) + 1
        return seen[n] == 1
    return True


r = run_search(flaky, n0=125, max_n=10 ** 5)
assert r["n_star"] == 980, r["n_star"]
assert ["confirm" in p[1] for p in r["probes"]].count(True) >= 5

# the above probe climbs: a noisy fake whose bisect saw an unlucky fail at 1100 (true
# capacity 1300) must not stop at ~1100. Phase "bisect" fails 1100+ once; everything else is
# truthful. The climb (2 of 3 at each step up) carries N* to the true value's resolution.
unlucky = {"done": False}


def noisy(n, phase):
    if phase == "bisect" and 1100 <= n <= 1300 and not unlucky["done"]:
        unlucky["done"] = True
        return False
    return n <= 1300


r = run_search(noisy, n0=125, max_n=10 ** 5, tol=0.02)
assert unlucky["done"]
assert 1300 / 1.02 <= r["n_star"] <= 1300, r["n_star"]
assert [p[1] for p in r["probes"]].count("above") >= 3, r["probes"]
assert r["bound"] == "budget" and r["interval"][1] > 1300

# climbing stops at max_n with bound "cap"
r = run_search(lambda n, ph: n <= 1000 or ph == "above", n0=125, max_n=1100, tol=0.02)
assert r["n_star"] == 1100 and r["bound"] == "cap", r

# resolution: growth ** (1 / 10) - 1
close = lambda a, b: abs(a - b) < 1e-4
assert close(resolution_tol(1.6), 0.04812) and close(resolution_tol(2.0), 0.07177)
assert close(resolution_tol(1.4), 0.03422) and close(resolution_tol(1.6, 20), 0.02378)
# at 10 steps per level, a search resolves N* within one step: the old level is exact
for true_n in (97, 153, 154, 1000, 6400):
    r = run_search(lambda n, ph: n <= true_n, n0=60, max_n=10 ** 6, tol=resolution_tol(1.6))
    assert true_n / 1.0482 <= r["n_star"] <= true_n, (true_n, r["n_star"])
# a warm start (factor 1.26) near the answer takes fewer probes than a cold one
cold = run_search(lambda n, ph: n <= 5000, n0=60, max_n=10 ** 6, tol=resolution_tol(1.6))
warm = run_search(lambda n, ph: n <= 5000, n0=4700, max_n=10 ** 6, tol=resolution_tol(1.6), factor=1.26)
assert len(warm["probes"]) < len(cold["probes"]), (len(warm["probes"]), len(cold["probes"]))
assert abs(warm["n_star"] - cold["n_star"]) <= 0.05 * 5000

# the old Gauntlet's level for N*: load_k = round(base * growth**k)
assert gauntlet_level(4, 1, 1.6) == (3, 4)          # 1, 2, 3, 4
assert gauntlet_level(153, 60, 1.6) == (1, 96)      # 60, 96, 154
assert gauntlet_level(154, 60, 1.6) == (2, 154)
assert gauntlet_level(59, 60, 1.6) == (None, 0)
assert gauntlet_level(80, 20, 1.4) == (4, 77)       # 20, 28, 39, 55, 77
print("PASS")
sys.exit(0)
