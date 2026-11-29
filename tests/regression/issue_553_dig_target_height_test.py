"""#553: dig_hill(target_height) and dig_bezier(start_height, end_height) are floor heights.

libtcod's dig takes a signed hill amplitude, so a positive height passed straight through
was a silent no-op on higher terrain. Now: every cell within the radius that is above the
floor is lowered to it; cells already at or below it are untouched (never raised).
"""
import sys
import mcrfpy

fails = []


def check(name, cond, detail=""):
    if not cond:
        fails.append(f"{name}: {detail}")


W, H = 40, 30

# ---- dig_bezier: a river on high terrain carves down to the floor ----
hm = mcrfpy.HeightMap((W, H), fill=1.0)
hm.dig_bezier(((2, 15), (12, 15), (28, 15), (38, 15)), 2.0, 2.0, 0.2, 0.2)
lo, hi = hm.min_max()
check("bezier carves", abs(lo - 0.2) < 1e-6, f"min is {lo}, expected 0.2")
check("bezier leaves the rest", hi == 1.0, f"max is {hi}")
check("bezier on the curve", abs(hm.get((20, 15)) - 0.2) < 1e-6, f"(20,15)={hm.get((20, 15))}")
check("bezier start point dug", abs(hm.get((2, 15)) - 0.2) < 1e-6, f"(2,15)={hm.get((2, 15))}")
check("bezier off the curve", hm.get((20, 5)) == 1.0, f"(20,5)={hm.get((20, 5))}")
carved = hm.count_in_range((0.0, 0.5))
check("bezier carved a channel", carved >= 36 * 3, f"only {carved} cells carved")

# The issue's reproduction: positive heights used to change 0 cells.
hm = mcrfpy.HeightMap((W, H), fill=1.0)
hm.dig_bezier(((2, 2), (10, 25), (30, 5), (38, 28)), 2.0, 0.8, 2.0, 0.8)
lo, hi = hm.min_max()
check("issue repro carves to the floor", abs(lo - 0.8) < 1e-6 and hi == 1.0, str((lo, hi)))
hm = mcrfpy.HeightMap((W, H), fill=1.0)
hm.dig_bezier(((2, 2), (10, 25), (30, 5), (38, 28)), 2.0, 2.0, 2.0, 1.5)
check("floor above terrain is a no-op", hm.min_max() == (1.0, 1.0), str(hm.min_max()))
hm.dig_bezier(((2, 2), (10, 25), (30, 5), (38, 28)), 2.0, 2.0, 0.8, 0.8)
check("issue repro: floor below terrain carves", abs(hm.min_max()[0] - 0.8) < 1e-6, str(hm.min_max()))

# Floor height interpolates from start to end.
hm = mcrfpy.HeightMap((W, H), fill=1.0)
hm.dig_bezier(((0, 15), (13, 15), (26, 15), (39, 15)), 1.0, 1.0, 0.1, 0.5)
a, b = hm.get((1, 15)), hm.get((38, 15))
check("bezier floor interpolates", a < b and abs(a - 0.1) < 0.05 and abs(b - 0.5) < 0.05, f"start {a}, end {b}")

# Cells already below the floor are left alone (never raised).
hm = mcrfpy.HeightMap((W, H), fill=1.0)
hm.fill(0.05, pos=(18, 13), size=(4, 4))
hm.dig_bezier(((2, 15), (12, 15), (28, 15), (38, 15)), 3.0, 3.0, 0.2, 0.2)
check("bezier leaves lower cells", abs(hm.get((19, 15)) - 0.05) < 1e-6,
      f"(19,15)={hm.get((19, 15))}")
check("bezier carves around them", abs(hm.get((10, 15)) - 0.2) < 1e-6, f"(10,15)={hm.get((10, 15))}")

# Negative floors are absolute too.
hm = mcrfpy.HeightMap((W, H), fill=0.0)
hm.dig_bezier(((2, 15), (12, 15), (28, 15), (38, 15)), 2.0, 2.0, -0.5, -0.5)
check("bezier negative floor", abs(hm.get((20, 15)) + 0.5) < 1e-6, f"(20,15)={hm.get((20, 15))}")

# ---- dig_hill: a flat pit at target_height ----
hm = mcrfpy.HeightMap((W, H), fill=1.0)
hm.dig_hill((20, 15), 4.0, 0.3)
check("dig_hill center", abs(hm.get((20, 15)) - 0.3) < 1e-6, f"center={hm.get((20, 15))}")
check("dig_hill flat floor", abs(hm.get((22, 16)) - 0.3) < 1e-6, f"(22,16)={hm.get((22, 16))}")
check("dig_hill outside radius", hm.get((25, 15)) == 1.0, f"(25,15)={hm.get((25, 15))}")
check("dig_hill min", abs(hm.min_max()[0] - 0.3) < 1e-6, str(hm.min_max()))

hm = mcrfpy.HeightMap((W, H), fill=0.1)
hm.dig_hill((20, 15), 4.0, 0.3)
check("dig_hill never raises", abs(hm.min_max()[1] - 0.1) < 1e-6,
      str(hm.min_max()))

hm = mcrfpy.HeightMap((W, H), fill=0.0)
hm.dig_hill(center=(20, 15), radius=3.0, target_height=-1.0)
check("dig_hill negative floor", abs(hm.get((20, 15)) + 1.0) < 1e-6 and abs(hm.get((21, 16)) + 1.0) < 1e-6,
      f"center={hm.get((20, 15))} (21,16)={hm.get((21, 16))}")

if fails:
    for f in fails:
        print("FAIL", f)
    sys.exit(1)
print("PASS")
sys.exit(0)
