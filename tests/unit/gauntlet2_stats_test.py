"""Gauntlet 2 (#781) statistics against hand-computed values, and the bootstrap CI against
known cases. Pure Python (no engine API), so it is cheap in the suite."""
import math
import os
import random
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "benchmarks", "gauntlet2"))
import stats  # noqa: E402


def close(a, b, eps=1e-9):
    assert abs(a - b) <= eps, "%r != %r" % (a, b)


# type-7 percentiles, by hand: [1,2,3,4] -> h = 3q
close(stats.percentile([4, 1, 3, 2], 50), 2.5)
close(stats.percentile([1, 2, 3, 4], 95), 3.85)
close(stats.percentile([1, 2, 3, 4], 99), 3.97)
close(stats.percentile([1, 2, 3, 4], 0), 1)
close(stats.percentile([1, 2, 3, 4], 100), 4)
close(stats.percentile([7], 99), 7)

# one window, by hand: 1, 2, 3, 4, 10 ms
w = stats.window_stats([1000, 2000, 3000, 4000, 10000], gc_marks={4: 2})
close(w["mean_ms"], 4.0)
close(w["p50_ms"], 3.0)
close(w["p90_ms"], 7.6)      # h = 3.6 -> 4 + 0.6 * 6
close(w["p95_ms"], 8.8)      # h = 3.8
close(w["max_ms"], 10.0)
close(w["stddev_ms"], round(math.sqrt(12.5), 4))   # sample variance 50 / 4
close(w["mode_bin_ms"], 1.125)   # all bins hold one frame: the lowest wins, [1.00, 1.25) centre
close(w["low_1pct_fps"], 100.0)  # ceil(5/100) = 1 slowest frame, 10 ms
close(w["tail_share"], 0.5)      # frames > 2 x 3 ms: 10 of 20 ms
assert w["spikes"] == [[4, 10.0, "gc2"]], w["spikes"]   # > 3 x median, tagged with its GC
assert w["over_16_7"] == 0 and w["over_33_3"] == 0
w = stats.window_stats([1000, 1100, 1200, 2000, 17000, 40000])
close(w["mode_bin_ms"], 1.125)   # 1.0, 1.1, 1.2 share bin [1.00, 1.25)
assert w["over_16_7"] == 2 and w["over_33_3"] == 1

# 1% low over 200 frames: the slowest ceil(2) = 2 frames, 20 and 30 ms -> 1000 / 25
f = [5000] * 198 + [20000, 30000]
close(stats.window_stats(f)["low_1pct_fps"], 40.0)

# event / quiet split: events at 2 with k = 2 -> frames 2, 3, 4 are event frames
es = stats.event_split([1000, 1000, 9000, 3000, 2000, 1000, 1000], [2], k=2)
assert es["event"]["n"] == 3 and es["quiet"]["n"] == 4
close(es["event"]["max_ms"], 9.0)
close(es["quiet"]["max_ms"], 1.0)

# raw arrays survive the pack
raw = [random.Random(3).randrange(100, 500000) for _ in range(1500)]
assert stats.unpack_frames(stats.pack_frames(raw)) == raw

# bootstrap, degenerate known case: constant samples, B 10% slower -> exactly +10% [10, 10]
d, lo, hi = stats.bootstrap_delta([1000] * 50, [1100] * 60, "p95", reps=200)
close(d, 10.0, 1e-9)
close(lo, 10.0, 1e-9)
close(hi, 10.0, 1e-9)
assert stats.verdict(d, lo, hi, None) == "slower"
assert stats.verdict(-3.0, -4.0, -2.0, 5.0) == "no change (inside A/A floor)"
assert stats.verdict(1.0, -0.5, 2.0, None) == "no change"

# bootstrap vs the normal approximation for a difference of means (large n):
# half-width ~ 1.96 * sqrt(sa^2/na + sb^2/nb) / mean_a * 100
rng = random.Random(1)
a = [rng.gauss(10000, 1000) for _ in range(1000)]
b = [rng.gauss(10300, 1000) for _ in range(1000)]
d, lo, hi = stats.bootstrap_delta(a, b, "mean", reps=600, seed=5)
ma = sum(a) / len(a)
sa = math.sqrt(sum((x - ma) ** 2 for x in a) / (len(a) - 1))
mb = sum(b) / len(b)
sb = math.sqrt(sum((x - mb) ** 2 for x in b) / (len(b) - 1))
expect = 1.96 * math.sqrt(sa ** 2 / len(a) + sb ** 2 / len(b)) / ma * 100.0
half = (hi - lo) / 2.0
assert abs(half - expect) / expect < 0.15, (half, expect)
assert lo < d < hi and lo > 0, (d, lo, hi)   # a real 3% shift is resolved

# A/A: two samples of one distribution -> the CI holds zero
c = [rng.gauss(10000, 1000) for _ in range(1000)]
d, lo, hi = stats.bootstrap_delta(a, c, "p50", reps=400)
assert lo <= 0 <= hi, (d, lo, hi)

close(stats.geomean([2, 8]), 4.0)

# modal bin on integer microseconds: [k*250, (k+1)*250) exactly, no float edge
mode, counts = stats.modal_bin([249, 250, 250, 499, 500])
close(mode, 0.375)                      # bin 1 = [250, 500) holds 3; centre 375 us
assert counts == {0: 1, 1: 3, 2: 1}, counts
mode, counts = stats.modal_bin([1000, 1100, 1200, 2000])
close(mode, 1.125)                      # 1000, 1100, 1200 share bin 4 = [1000, 1250)
assert counts[4] == 3

# leg bootstrap. Legs constant inside, different between legs: A legs 1000 and 1200 us,
# B legs 1100 and 1300 us. Estimator: median over legs -> A 1100, B 1200: +9.09%.
# All variance is between legs, so the CI must be wide and hold zero (a pooled-frame
# bootstrap would call it a sure +9%).
A = [[1000] * 300, [1200] * 300]
B = [[1100] * 300, [1300] * 300]
d, lo, hi = stats.bootstrap_legs(A, B, "p50", reps=800)
close(d, 100.0 / 11.0, 1e-9)
assert lo < 0 < d < hi, (d, lo, hi)
assert lo <= (1100 - 1200) / 1200 * 100 + 1e-9 and hi >= (1300 - 1000) / 1000 * 100 - 1e-9, (lo, hi)
# degenerate: every leg constant and the same -> exactly the shift, zero width
d, lo, hi = stats.bootstrap_legs([[1000] * 100] * 3, [[1100] * 100] * 3, "p95", reps=200)
close(d, 10.0)
close(lo, 10.0)
close(hi, 10.0)
# a real 3% shift with consistent legs is resolved
rng2 = random.Random(11)
A = [[rng2.gauss(10000, 800) for _ in range(600)] for _ in range(3)]
B = [[rng2.gauss(10300, 800) for _ in range(600)] for _ in range(3)]
d, lo, hi = stats.bootstrap_legs(A, B, "p50", reps=400)
assert 0 < lo < d < hi, (d, lo, hi)
print("PASS")
sys.exit(0)
