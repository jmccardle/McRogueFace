"""Regression test for issue 561: HeightMap.sparse_kernel with a zero-sum kernel.

sparse_kernel / sparse_kernel_from divided by the sum of the (in-bounds) weights, so the
usual edge-detect kernel (8 at the centre, -1 on the eight neighbours) filled the map with
inf/nan without an error.

Now:
  * normalize=True (the default) keeps dividing by the in-bounds weight sum, and raises
    ValueError -- naming normalize=False -- when that sum is zero for any cell, leaving the
    destination untouched;
  * normalize=False applies the weights as given (out-of-bounds neighbours contribute 0);
  * no non-finite value is ever written silently.
"""
import math
import sys

import mcrfpy

failures = []


def check(name, cond):
    if not cond:
        failures.append(name)
        print(f"FAIL: {name}")


def all_finite(hm):
    w, h = hm.size
    return all(math.isfinite(hm.get((x, y))) for y in range(h) for x in range(w))


def values(hm):
    w, h = hm.size
    return [hm.get((x, y)) for y in range(h) for x in range(w)]


EDGE = {(dx, dy): -1.0 for dx in (-1, 0, 1) for dy in (-1, 0, 1)}
EDGE[(0, 0)] = 8.0

# A ramp: interior Laplacian of a linear function is 0, so the expected values are easy.
W, H = 6, 5
src = mcrfpy.HeightMap((W, H), fill=0.0)
for y in range(H):
    for x in range(W):
        src[x, y] = float(x + 10 * y)
before = values(src)

# --- 1. default (normalize=True) with a zero-sum kernel raises, says how to fix it ---
try:
    src.sparse_kernel(EDGE)
    check("sparse_kernel zero-sum raises ValueError", False)
except ValueError as e:
    check("sparse_kernel error mentions normalize=False", "normalize=False" in str(e))
check("sparse_kernel failure leaves source untouched", values(src) == before)

dst = mcrfpy.HeightMap((W, H), fill=7.0)
try:
    dst.sparse_kernel_from(src, EDGE)
    check("sparse_kernel_from zero-sum raises ValueError", False)
except ValueError as e:
    check("sparse_kernel_from error mentions normalize=False", "normalize=False" in str(e))
check("sparse_kernel_from failure leaves destination untouched", values(dst) == [7.0] * (W * H))
try:
    src.sparse_kernel(EDGE, normalize=True)
    check("explicit normalize=True zero-sum raises", False)
except ValueError:
    pass

# --- 2. nonzero total, but zero in-bounds sum at an edge cell: still raises ---
lopsided = {(-1, 0): 1.0, (0, 0): 1.0, (1, 0): -1.0}   # total 1; at x=0 the in-bounds sum is 0
try:
    src.sparse_kernel(lopsided)
    check("zero in-bounds sum at an edge raises ValueError", False)
except ValueError as e:
    check("edge zero-sum error mentions normalize=False", "normalize=False" in str(e))

# --- 3. normalize=False applies the weights as given ---
edges = src.sparse_kernel(EDGE, normalize=False)
check("normalize=False result is finite", all_finite(edges))
for y in range(1, H - 1):
    for x in range(1, W - 1):
        check(f"interior Laplacian of a ramp is 0 at ({x},{y})", abs(edges.get((x, y))) < 1e-3)
# corner (0,0): 8*v00 - (v10 + v01 + v11), out-of-bounds neighbours contribute nothing
v = lambda x, y: float(x + 10 * y)
expected_corner = 8 * v(0, 0) - (v(1, 0) + v(0, 1) + v(1, 1))
check("normalize=False corner is the plain weighted sum",
      abs(edges.get((0, 0)) - expected_corner) < 1e-3)

dst2 = mcrfpy.HeightMap((W, H), fill=0.0)
check("sparse_kernel_from normalize=False returns None",
      dst2.sparse_kernel_from(src, EDGE, normalize=False) is None)
check("sparse_kernel_from normalize=False matches sparse_kernel", values(dst2) == values(edges))

# un-normalised scaling kernel: weight 2 doubles the map
doubled = src.sparse_kernel({(0, 0): 2.0}, normalize=False)
check("normalize=False single weight 2 doubles", values(doubled) == [2 * b for b in before])
same = src.sparse_kernel({(0, 0): 2.0})
check("normalize=True single weight 2 is identity", values(same) == before)

# --- 4. normal kernels behave as before under the default ---
const = mcrfpy.HeightMap((W, H), fill=3.0)
box = {(dx, dy): 1.0 for dx in (-1, 0, 1) for dy in (-1, 0, 1)}
blurred = const.sparse_kernel(box)
check("box blur of a constant map is the constant (edges renormalised)",
      all(abs(b - 3.0) < 1e-5 for b in values(blurred)))

# --- 5. overflow is not written silently either ---
big = mcrfpy.HeightMap((3, 3), fill=1e30)
try:
    out = big.sparse_kernel({(0, 0): 1e30}, normalize=False)
    check("overflowing result is not returned silently", all_finite(out))
except (ValueError, OverflowError):
    pass

# --- 6. normalize is keyword-only (a bare positional False says nothing at the call site) ---
try:
    src.sparse_kernel({(0, 0): 2.0}, False)
    check("positional normalize is rejected", False)
except TypeError:
    pass

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
