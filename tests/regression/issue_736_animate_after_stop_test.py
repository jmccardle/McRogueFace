"""#736: animate() after stop() must not snap the property to the stopped target."""
import sys
import mcrfpy

mcrfpy.current_scene = mcrfpy.Scene("p736")


def approx(a, b):
    return abs(a - b) < 1e-3


def check(cond, msg):
    if not cond:
        print("FAIL:", msg)
        sys.exit(1)


# --- Entity3D: stopped animation, then a new animate() on the same property
e = mcrfpy.Entity3D()
a = e.animate("pitch", 90.0, 1.0, mcrfpy.Easing.LINEAR)
for _ in range(5):
    mcrfpy.step(0.1)
a.stop()
check(approx(e.pitch, 45.0), f"after stop pitch={e.pitch}")
e.animate("pitch", 0.0, 1.0, mcrfpy.Easing.LINEAR)
check(approx(e.pitch, 45.0), f"animate() after stop snapped pitch to {e.pitch}")
mcrfpy.step(0.1)
check(approx(e.pitch, 40.5), f"pitch after step={e.pitch}")

# --- 2D drawable, same path
f = mcrfpy.Frame(pos=(0, 0), size=(10, 10))
a = f.animate("x", 100.0, 1.0, mcrfpy.Easing.LINEAR)
for _ in range(5):
    mcrfpy.step(0.1)
a.stop()
check(approx(f.x, 50.0), f"frame after stop x={f.x}")
f.animate("x", 0.0, 1.0, mcrfpy.Easing.LINEAR)
check(approx(f.x, 50.0), f"Frame.animate() after stop snapped x to {f.x}")
mcrfpy.step(0.1)
check(approx(f.x, 45.0), f"frame x after step={f.x}")

# --- Default mode for a RUNNING animation is unchanged: replace completes it
g = mcrfpy.Frame(pos=(0, 0), size=(10, 10))
g.animate("x", 100.0, 1.0, mcrfpy.Easing.LINEAR)
for _ in range(5):
    mcrfpy.step(0.1)
g.animate("x", 0.0, 1.0, mcrfpy.Easing.LINEAR)
check(approx(g.x, 100.0), f"replacing a running animation should jump to its end, x={g.x}")

# --- A stopped animation must not block RAISE_ERROR / hold the queue
h = mcrfpy.Frame(pos=(0, 0), size=(10, 10))
a = h.animate("x", 100.0, 1.0, mcrfpy.Easing.LINEAR)
mcrfpy.step(0.1)
a.stop()
try:
    h.animate("x", 0.0, 1.0, mcrfpy.Easing.LINEAR, conflict_mode="error")
except RuntimeError as ex:
    check(False, f"stopped animation still counted as a conflict: {ex}")

print("PASS")
sys.exit(0)
