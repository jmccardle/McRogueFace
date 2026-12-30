"""mcrfpy.metrics (#822): every get_metrics() key as a live, read-only property.

One table in C++ makes both the properties and get_metrics()'s dict, so the two cannot drift:
the same names (no key without a property, no property without a key), the same values read at
the same moment, the same types. A property reads its one counter: no dict is built per read.
"""
import mcrfpy
from mcrfpy import automation
import os
import sys
import tempfile
import tracemalloc

failures = []


def check(cond, label):
    print(("  PASS: " if cond else "  FAIL: ") + label)
    if not cond:
        failures.append(label)


def raises(exc, f, *a):
    try:
        f(*a)
    except exc:
        return True
    except Exception as e:  # the wrong exception is a failure, not a pass
        print("    raised %r" % (e,))
        return False
    return False


# Wall-clock values move between two reads on their own; everything else holds still while no
# frame runs and no other thread touches the engine.
WALL_CLOCK = {"runtime"}

m = mcrfpy.metrics
check(isinstance(m, mcrfpy.Metrics), "mcrfpy.metrics is a Metrics")
check(mcrfpy.metrics is m, "one object")
check(raises(TypeError, mcrfpy.Metrics), "Metrics() cannot be constructed")
check(len(repr(m)) < 100 and "Metrics" in repr(m), "repr is short: %r" % repr(m))

# -- the names: properties == keys ---------------------------------------------------------------
props = {n for n, v in vars(mcrfpy.Metrics).items()
         if not n.startswith("_") and type(v).__name__ == "getset_descriptor"}
keys = set(mcrfpy.get_metrics().keys())
check(len(keys) == 31, "get_metrics() still has its 31 keys (%d)" % len(keys))
check(props == keys, "properties == get_metrics() keys (only props: %s, only keys: %s)"
      % (sorted(props - keys), sorted(keys - props)))
check(set(n for n in dir(m) if not n.startswith("_")) == keys, "dir(mcrfpy.metrics) lists exactly the keys")

for name in sorted(keys):
    doc = getattr(mcrfpy.Metrics, name).__doc__ or ""
    check(doc.startswith("(int, read-only)") or doc.startswith("(float, read-only)"),
          "%s's docstring starts with its type: %r" % (name, doc[:40]))
    check(raises(AttributeError, setattr, m, name, 1), "%s is read-only" % name)

# -- some state, so the values are not all zero ------------------------------------------------
scene = mcrfpy.Scene("metrics822")
grid = mcrfpy.Grid(grid_size=(10, 10), pos=(0, 0), size=(160, 160), texture=mcrfpy.default_texture)
layer = mcrfpy.TileLayer(name="ground", z_index=0)
grid.add_layer(layer)
for x in range(10):
    for y in range(10):
        layer.set((x, y), 0)
for i in range(3):
    grid.entities.append(mcrfpy.Entity(grid_pos=(i, i)))
scene.children.append(grid)
scene.children.append(mcrfpy.Frame(pos=(200, 10), size=(20, 20)))
scene.children.append(mcrfpy.Caption(text="metrics", pos=(200, 50)))
mcrfpy.current_scene = scene

frame0 = m.current_frame
sim0 = m.simulation_time_ms
for _ in range(5):
    mcrfpy.step(0.016)
check(m.current_frame == frame0 + 5, "current_frame advances by one per step() (%d -> %d)"
      % (frame0, m.current_frame))
check(m.simulation_time_ms > sim0, "simulation_time_ms advances with step() (%d -> %d)"
      % (sim0, m.simulation_time_ms))
sim1 = m.simulation_time_ms
mcrfpy.step(0.25)
check(m.simulation_time_ms - sim1 == 250, "step(0.25) moves simulation_time_ms by 250 (%d)"
      % (m.simulation_time_ms - sim1))

# A screenshot renders, which publishes the per-frame render counters.
shot = os.path.join(tempfile.mkdtemp(), "metrics822.png")
automation.screenshot(shot)
os.remove(shot)

# -- the values: each property equals the dict read at the same moment -------------------------
d = mcrfpy.get_metrics()
check(d["draw_calls"] > 0 and d["total_entities"] == 3, "the render published counters (%d draws, %d entities)"
      % (d["draw_calls"], d["total_entities"]))
for name, value in d.items():
    got = getattr(m, name)
    check(type(got) is type(value), "%s: same type (%s, dict %s)" % (name, type(got).__name__, type(value).__name__))
    if name in WALL_CLOCK:
        check(got >= value, "%s: monotonic (%r >= %r)" % (name, got, value))
        check(getattr(m, name) >= got, "%s: monotonic on a second read" % name)
    else:
        check(got == value, "%s: property %r == get_metrics() %r" % (name, got, value))

# -- a read builds no dict -----------------------------------------------------------------------
def peak_of(f, n):
    tracemalloc.start()
    tracemalloc.reset_peak()
    base, _ = tracemalloc.get_traced_memory()
    for _ in range(n):
        f()
    _, peak = tracemalloc.get_traced_memory()
    tracemalloc.stop()
    return peak - base

dict_peak = peak_of(mcrfpy.get_metrics, 100)
prop_peak = peak_of(lambda: (m.current_frame, m.simulation_time_ms, m.frame_time, m.runtime), 10000)
check(dict_peak > 800, "the probe has teeth: get_metrics() peaks above 800 bytes (%d)" % dict_peak)
check(prop_peak < 200, "10000 property reads peak below 200 bytes, no dict (%d)" % prop_peak)

if failures:
    print("FAIL: %d check(s): %s" % (len(failures), failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
