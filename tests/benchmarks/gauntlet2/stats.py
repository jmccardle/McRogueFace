"""Frame-time statistics for Gauntlet 2 (#781). Pure Python: no mcrfpy import.

Runs in the engine's interpreter (window statistics as they are measured) and in the
host's (compare / report / bridge). Frame times are integer microseconds.

Definitions (README.md, "Statistics"):
- percentile: linear interpolation between closest ranks (Hyndman-Fan type 7, numpy's
  default): rank h = (n - 1) * q / 100, value = s[floor h] + (h - floor h) * (s[floor h + 1] - s[floor h]).
- modal bin: the fullest bin of a 250 us histogram (integer bins us // 250); ties go to the
  lower bin. Reported as the bin's centre.
- 1% low FPS: 1000 / mean (ms) of the slowest ceil(n / 100) frames.
- tail share: fraction of the window's total time spent in frames longer than 2 x median.
- spikes: frames longer than 3 x median, as [index, ms, gc tag or null].
"""
import array
import base64
import math
import random
import sys
import zlib

BUDGET_MS = 1000.0 / 60.0          # 16.667
BUDGET_30_MS = 1000.0 / 30.0       # 33.333
BIN_MS = 0.25


# ---------------------------------------------------------------- order statistics
def percentile_sorted(s, q):
    """Type-7 percentile of an already sorted sequence. q in [0, 100]."""
    n = len(s)
    if n == 0:
        raise ValueError("percentile of an empty window")
    if n == 1:
        return float(s[0])
    h = (n - 1) * (q / 100.0)
    lo = int(math.floor(h))
    hi = min(lo + 1, n - 1)
    return s[lo] + (h - lo) * (s[hi] - s[lo])


def percentile(values, q):
    return percentile_sorted(sorted(values), q)


def median(values):
    return percentile(values, 50.0)


def mean(values):
    if not values:
        raise ValueError("mean of an empty window")
    return sum(values) / float(len(values))


def geomean(values):
    vals = list(values)
    if not vals:
        raise ValueError("geometric mean of nothing")
    for v in vals:
        if not v > 0:
            raise ValueError("geometric mean needs positive values, got %r" % (v,))
    return math.exp(sum(math.log(v) for v in vals) / len(vals))


BIN_US = 250


def modal_bin(frames_us, bin_us=BIN_US):
    """The fullest bin [k*bin_us, (k+1)*bin_us) of integer microseconds (exact integer
    binning: no float edge effects). Returns (centre in ms, {k: count})."""
    counts = {}
    for t in frames_us:
        k = int(t) // bin_us
        counts[k] = counts.get(k, 0) + 1
    best = None
    for k in sorted(counts):
        if best is None or counts[k] > counts[best]:
            best = k
    return (best * bin_us + bin_us / 2.0) / 1000.0, counts


def low_1pct_fps(frames_ms):
    s = sorted(frames_ms, reverse=True)
    k = max(1, int(math.ceil(len(s) / 100.0)))
    return 1000.0 / mean(s[:k])


def tail_share(frames_ms, med=None):
    if med is None:
        med = median(frames_ms)
    total = sum(frames_ms)
    if total <= 0:
        raise ValueError("window has no time in it")
    return sum(t for t in frames_ms if t > 2.0 * med) / total


# ---------------------------------------------------------------- one window
def window_stats(frames_us, gc_marks=None, budget_ms=BUDGET_MS, with_histogram=False):
    """Every statistic of section 4.4 for one window of frame times (int microseconds).

    gc_marks: {frame index: highest generation collected in that frame}.
    """
    if not frames_us:
        raise ValueError("window has no frames")
    ms = [u / 1000.0 for u in frames_us]
    s = sorted(ms)
    n = len(s)
    mu = sum(s) / n
    var = sum((x - mu) ** 2 for x in s) / (n - 1) if n > 1 else 0.0
    med = percentile_sorted(s, 50.0)
    mode, counts = modal_bin(frames_us)
    gc_marks = gc_marks or {}
    spikes = []
    for i, t in enumerate(ms):
        if t > 3.0 * med:
            g = gc_marks.get(i)
            spikes.append([i, round(t, 3), ("gc%d" % g) if g is not None else None])
    out = {
        "n": n,
        "mean_ms": round(mu, 4),
        "stddev_ms": round(math.sqrt(var), 4),
        "p50_ms": round(med, 4),
        "mode_bin_ms": round(mode, 4),
        "p90_ms": round(percentile_sorted(s, 90.0), 4),
        "p95_ms": round(percentile_sorted(s, 95.0), 4),
        "p99_ms": round(percentile_sorted(s, 99.0), 4),
        "p999_ms": round(percentile_sorted(s, 99.9), 4),
        "max_ms": round(s[-1], 4),
        "over_16_7": sum(1 for t in s if t > budget_ms),
        "over_33_3": sum(1 for t in s if t > BUDGET_30_MS),
        "low_1pct_fps": round(low_1pct_fps(ms), 3),
        "tail_share": round(tail_share(ms, med), 5),
        "spikes": spikes,
        "p999_indicative": n < 1000,
    }
    if with_histogram:
        out["histogram"] = {"bin_us": BIN_US, "counts": {str(k): v for k, v in sorted(counts.items())}}
    return out


def event_split(frames_us, event_indices, k=2, gc_marks=None):
    """Statistics for event frames (each event frame and the next k) and quiet frames."""
    ev = set()
    for i in event_indices:
        for j in range(i, i + k + 1):
            if 0 <= j < len(frames_us):
                ev.add(j)
    event = [frames_us[i] for i in sorted(ev)]
    quiet = [t for i, t in enumerate(frames_us) if i not in ev]
    return {
        "k": k,
        "event": window_stats(event) if event else None,
        "quiet": window_stats(quiet) if quiet else None,
    }


# ---------------------------------------------------------------- bootstrap
STATS = {
    "p50": lambda s: percentile_sorted(s, 50.0),
    "p95": lambda s: percentile_sorted(s, 95.0),
    "p99": lambda s: percentile_sorted(s, 99.0),
    "mean": lambda s: sum(s) / len(s),
}


def bootstrap_delta(a, b, stat="p50", reps=2000, ci=0.95, seed=781):
    """Percent change of `stat` from sample a to sample b, with a percentile bootstrap CI.

    Each replicate resamples a and b independently, with replacement, at their own sizes.
    Returns (delta_pct, lo_pct, hi_pct). Deterministic for a given seed.
    """
    if not a or not b:
        raise ValueError("bootstrap needs two non-empty samples")
    f = STATS[stat]
    sa, sb = sorted(a), sorted(b)
    base = f(sa)
    if base <= 0:
        raise ValueError("bootstrap baseline statistic is not positive")
    point = (f(sb) - base) / base * 100.0
    rng = random.Random(seed)
    na, nb = len(a), len(b)
    choice = rng.randrange
    deltas = []
    for _ in range(reps):
        ra = sorted([a[choice(na)] for _ in range(na)])
        rb = sorted([b[choice(nb)] for _ in range(nb)])
        fa = f(ra)
        deltas.append((f(rb) - fa) / fa * 100.0)
    deltas.sort()
    alpha = (1.0 - ci) / 2.0
    return point, percentile_sorted(deltas, alpha * 100.0), percentile_sorted(deltas, (1 - alpha) * 100.0)


def _block_resample(x, block, rng):
    """Circular moving-block resample of x to its own length (keeps frame-to-frame
    correlation, such as a tick burst every few frames, inside a block)."""
    n = len(x)
    b = max(1, min(block, n))
    out = []
    while len(out) < n:
        s0 = rng.randrange(n)
        out.extend(x[(s0 + j) % n] for j in range(b))
    return out[:n]


def leg_estimate(legs, stat):
    """The reported estimator: the median over legs of each leg's statistic."""
    f = STATS[stat]
    return percentile_sorted(sorted(f(sorted(l)) for l in legs), 50.0)


def bootstrap_legs(a_legs, b_legs, stat="p50", reps=2000, ci=0.95, block=60, seed=781):
    """Percent change of the leg-median `stat` from A to B, with a hierarchical bootstrap CI.

    a_legs, b_legs: lists of legs, each a list of frame times. A replicate draws each side's
    legs with replacement (leg-to-leg variance: thermal drift, load, run order), block-
    resamples every drawn leg's frames (frame-level variance, keeping correlation inside
    `block` frames) and applies the same estimator as the point value: the median over legs.
    Returns (delta_pct, lo_pct, hi_pct)."""
    if not a_legs or not b_legs or not all(a_legs) or not all(b_legs):
        raise ValueError("bootstrap needs non-empty legs on both sides")
    f = STATS[stat]
    base = leg_estimate(a_legs, stat)
    if base <= 0:
        raise ValueError("bootstrap baseline statistic is not positive")
    point = (leg_estimate(b_legs, stat) - base) / base * 100.0
    rng = random.Random(seed)

    def draw(legs):
        vals = []
        for _ in range(len(legs)):
            leg = legs[rng.randrange(len(legs))]
            vals.append(f(sorted(_block_resample(leg, block, rng))))
        vals.sort()
        return percentile_sorted(vals, 50.0)

    deltas = []
    for _ in range(reps):
        fa = draw(a_legs)
        deltas.append((draw(b_legs) - fa) / fa * 100.0)
    deltas.sort()
    alpha = (1.0 - ci) / 2.0
    return point, percentile_sorted(deltas, alpha * 100.0), percentile_sorted(deltas, (1 - alpha) * 100.0)


def verdict(delta_pct, lo, hi, noise_floor_pct):
    """'no change' if the CI holds zero or |delta| is inside the A/A noise floor."""
    if lo <= 0.0 <= hi:
        return "no change"
    if noise_floor_pct is not None and abs(delta_pct) <= noise_floor_pct:
        return "no change (inside A/A floor)"
    return "faster" if delta_pct < 0 else "slower"


# ---------------------------------------------------------------- raw arrays
def pack_frames(frames_us):
    """int32 little-endian microseconds -> zlib -> base64 text."""
    arr = array.array("i", (int(min(t, 2 ** 31 - 1)) for t in frames_us))
    if sys.byteorder != "little":
        arr.byteswap()
    return base64.b64encode(zlib.compress(arr.tobytes(), 9)).decode("ascii")


def unpack_frames(text):
    arr = array.array("i")
    arr.frombytes(zlib.decompress(base64.b64decode(text)))
    if sys.byteorder != "little":
        arr.byteswap()
    return list(arr)
