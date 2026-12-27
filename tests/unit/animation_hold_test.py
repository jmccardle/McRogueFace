"""#806: stepped animation, a pose rate (hold=).

An animation with hold=h shows its eased value sampled only at whole multiples of h on the
engine's animation clock (the sum of the frame times animations are advanced by, from 0 at
startup), and keeps that sample in between. Two animations with the same hold change on the
same frames, wherever they started. The end value lands exactly at the end. Chains and groups
pass their hold to steps that set none.

The clock starts at 0 and only this script moves it, so the test tracks it itself (`clock`).
Frame times are powers of two (1/64 s), exact in float, except the 1/60 case at the end.
"""
import math
import os
import sys
import tempfile

import mcrfpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _skin_gltf import write_skinned_gltf  # noqa: E402

fails = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        fails.append(msg)


def raises(exc, fn, *a, **k):
    try:
        fn(*a, **k)
    except exc as e:
        return str(e) or exc.__name__
    except Exception as e:  # noqa: BLE001
        print("    (raised %s: %s)" % (type(e).__name__, e))
        return None
    return None


DT = 1.0 / 64.0
clock = 0.0


def step(n=1, dt=DT):
    global clock
    for _ in range(n):
        mcrfpy.step(dt)
        clock += dt


def frame():
    return mcrfpy.Frame(pos=(0, 0), size=(10, 10))


# --- values hold between boundaries, change at them (and the start value until the first) ---
f = frame()
a = f.animate("x", 100.0, 1.0, hold=0.125)
check(a.hold == 0.125, "Animation.hold reads back (%r)" % a.hold)
xs = []
for _ in range(64):
    step()
    xs.append(f.x)
check(all(x == 0.0 for x in xs[:7]), "before the first boundary: the start value (%r)" % xs[:7])
ok = True
for i, x in enumerate(xs[:63]):
    n = i + 1                         # frames run; clock = n/64
    expect = 100.0 * (n // 8) * 0.125
    if abs(x - expect) > 1e-4:
        ok = False
        print("    frame %d: x=%r, expected %r" % (n, x, expect))
check(ok, "x is the sample at the last multiple of 0.125 (8 frames per hold)")
check(xs[63] == 100.0 and a.is_complete, "the end value, exactly, at the end")
check(a.get_current_value() == 100.0, "get_current_value is the value shown")

# a duration off the hold grid still ends exactly at its end
f = frame()
a = f.animate("x", 100.0, 0.3, mcrfpy.Easing.EASE_IN_OUT, hold=0.125)
seen = []
for _ in range(20):                    # 20/64 = 0.3125 >= 0.3
    step()
    seen.append(f.x)
check(not a.is_complete or seen[-1] == 100.0, "ends at 0.3, off the grid")
check(seen[-1] == 100.0, "end value exact (%r)" % seen[-1])
check(seen[-2] == seen[-5], "the frames before the end still hold (%r)" % seen[-5:])

# --- two animations started out of phase change on the same frames ---
p, q = frame(), frame()
pa = p.animate("x", 100.0, 2.0, hold=0.125)
step(3)
qa = q.animate("y", 100.0, 2.0, hold=0.125)
pc, qc = [], []
last_p, last_q = p.x, q.y
for n in range(40):
    step()
    if p.x != last_p:
        pc.append(n)
    if q.y != last_q:
        qc.append(n)
    last_p, last_q = p.x, q.y
check(pc == qc and len(pc) >= 4, "changes on the same frames (%r vs %r)" % (pc, qc))
# q started 3 frames after a boundary... of its own start; its first sample is taken at the
# clock's next multiple of 0.125, i.e. at local time (that boundary - its start).
pa.stop()
qa.stop()

# --- every property type: int frame list, Color, Vector ---
s = mcrfpy.Sprite(pos=(0, 0))
start_clock = clock
s.animate("sprite_index", [0, 1, 2, 3, 4], 1.0, hold=0.5)
fr = frame()
fr.fill_color = mcrfpy.Color(0, 0, 0, 255)
fr.animate("fill_color", (200, 0, 0, 255), 1.0, hold=0.5)
fr.animate("pos", (64.0, 32.0), 1.0, hold=0.5)
idx, reds, poss = [], [], []
for _ in range(63):
    step()
    idx.append(s.sprite_index)
    reds.append(fr.fill_color.r)
    poss.append((fr.pos.x, fr.pos.y))
check(len(set(idx)) <= 3, "sprite_index holds (values %r)" % sorted(set(idx)))
check(len(set(reds)) <= 3 and len(set(poss)) <= 3,
      "Color and Vector hold (%d, %d distinct values)" % (len(set(reds)), len(set(poss))))
step(2)
check(s.sprite_index == 4 and fr.fill_color.r == 200 and (fr.pos.x, fr.pos.y) == (64.0, 32.0),
      "all three land on their end values")

# --- callback fires once, at the end ---
log = []
f = frame()
f.animate("x", 10.0, 0.25, hold=0.125, callback=lambda t, p_, v: log.append(v))
step(20)
check(log == [10.0], "callback once with the end value (%r)" % log)

# --- conflict modes unchanged: replace takes over, error raises ---
f = frame()
f.animate("x", 100.0, 1.0, hold=0.125)
check(raises(RuntimeError, f.animate, "x", 5.0, 1.0, hold=0.125, conflict_mode="error"),
      "conflict_mode='error' still raises")
f.animate("x", 5.0, 0.125)            # replace: the new one owns x
step(9)
check(f.x == 5.0, "replace still takes the property (%r)" % f.x)

# --- a chain with an inherited hold; a step's own hold wins; a nested chain inherits ---
f = frame()
inner = mcrfpy.AnimationChain((f, "w", 50.0, 0.5))
check(inner.hold is None, "a chain made without hold has none")
chain = mcrfpy.AnimationChain(
    (f, "x", 100.0, 0.5),
    (f, "y", 100.0, 0.5, None, {"hold": 0.25}),
    inner,
    hold=0.125)
check(chain.hold == 0.125 and inner.hold == 0.125, "chain.hold reads back; the nested chain inherited it")
chain.start()
xs, ys, ws = [], [], []
for _ in range(100):
    step()
    xs.append(f.x)
    ys.append(f.y)
    ws.append(f.w)
check(len(set(xs[:31])) <= 5, "first step (inherits 0.125): at most 5 values in 0.5 s (%d)" % len(set(xs[:31])))
ychanges = sum(1 for i in range(33, 63) if ys[i] != ys[i - 1])
check(ychanges <= 2, "second step (own hold 0.25): at most 2 changes in 0.5 s (%d)" % ychanges)
wchanges = sum(1 for i in range(65, 95) if ws[i] != ws[i - 1])
check(2 <= wchanges <= 4, "nested chain inherits 0.125: 3-4 changes in 0.5 s (%d)" % wchanges)
check(f.x == 100.0 and f.y == 100.0 and f.w == 50.0, "each step ends exactly on its value")

# a group passes it on too
g = frame()
grp = mcrfpy.AnimationGroup((g, "x", 64.0, 1.0), (g, "y", 64.0, 1.0), hold=0.25).start()
gx = []
for _ in range(63):
    step()
    gx.append((g.x, g.y))
check(len(set(gx)) <= 5, "a group's steps hold (%d distinct)" % len(set(gx)))
step(2)

# --- bone rotation with hold: the slerp sampled at the boundary ---
IDENT = (0.0, 0.0, 0.0, 1.0)


def zrot(deg):
    h = math.radians(deg) / 2
    return (0.0, 0.0, math.sin(h), math.cos(h))


def close(a_, b_, eps=1e-4):
    return a_ is not None and all(abs(x - y) < eps for x, y in zip(a_, b_))


tmp = tempfile.mkdtemp(prefix="mcrf806_")
model = mcrfpy.Model3D(write_skinned_gltf(
    os.path.join(tmp, "hold.gltf"),
    [("b0", -1, (0, 0, 0), IDENT, (1, 1, 1)), ("b1", 0, (0, 1, 0), IDENT, (1, 1, 1))],
    [((0, 0.5, 0), (0.1, 0.4, 0.1), 0), ((0, 1.5, 0), (0.1, 0.4, 0.1), 1)],
    {}))
# align to a 0.25 boundary so the expected samples are simple
while abs(clock / 0.25 - round(clock / 0.25)) > 1e-9:
    step()
e = mcrfpy.Entity3D(model=model)
e.animate("bone[b1].rotation", zrot(90), 1.0, hold=0.25)
rots = []
for _ in range(64):
    step()
    rots.append(e.get_bone_pose("b1")[0])
check(all(close(r, IDENT) for r in rots[:15]), "bone: rest until the first boundary")
check(all(close(r, zrot(22.5)) for r in rots[15:31]), "bone: the slerp at 0.25 (22.5 deg) held 16 frames")
check(all(close(r, zrot(45)) for r in rots[31:47]), "bone: 45 deg at 0.5, held")
check(close(rots[63], zrot(90)), "bone: 90 deg exactly at the end")

# a bone chain at a pose rate (the guide's breathing loop with hold=)
e2 = mcrfpy.Entity3D(model=model)
breath = mcrfpy.AnimationChain(
    mcrfpy.AnimationGroup((e2, "bone[b1].scale", (1.4, 1.0, 1.4), 0.5),
                          (e2, "bone[b1].rotation", zrot(-25), 0.5)),
    mcrfpy.AnimationGroup((e2, "bone[b1].scale", (1.0, 1.0, 1.0), 0.5),
                          (e2, "bone[b1].rotation", IDENT, 0.5)),
    loop=True, hold=1.0 / 8).start()
poses = []
for _ in range(64):
    step()
    poses.append(e2.get_bone_pose("b1"))
changes = sum(1 for i in range(1, 64) if poses[i] != poses[i - 1])
check(changes <= 8, "bone chain at 8 Hz: at most 8 pose changes a second (%d)" % changes)
breath.stop()

# --- 60 fps drawing, 12 Hz poses: changes every 5th frame ---
while abs(clock / (1 / 12) - round(clock / (1 / 12))) > 1e-6:   # noqa: E226
    step(1, 1.0 / 60)
f = frame()
f.animate("x", 120.0, 2.0, hold=1.0 / 12)
prev, at = f.x, []
for n in range(1, 31):
    step(1, 1.0 / 60)
    if f.x != prev:
        at.append(n)
    prev = f.x
check(at == [5, 10, 15, 20, 25, 30], "1/60 frames, hold 1/12: changes on every 5th frame (%r)" % at)

# --- validation ---
f = frame()
for bad in (0, 0.0, -0.1, float("nan"), float("inf"), float("-inf")):
    check(raises(ValueError, f.animate, "x", 1.0, 1.0, hold=bad), "hold=%r raises ValueError" % bad)
check(raises(ValueError, f.animate, "x", 1.0, 1.0, hold=1e-9), "a hold under a microsecond raises")
check(raises(TypeError, f.animate, "x", 1.0, 1.0, hold="fast"), "hold='fast' raises TypeError")
check(f.animate("x", 1.0, 0.1, hold=None).hold is None, "hold=None is continuous")
check(raises(ValueError, mcrfpy.AnimationChain, (f, "x", 1.0, 1.0), hold=0), "chain hold=0 raises")
check(raises(ValueError, mcrfpy.AnimationGroup, (f, "y", 1.0, 1.0), hold=float("nan")),
      "group hold=nan raises")
check(raises(ValueError, mcrfpy.AnimationChain, (f, "x", 1.0, 1.0, None, {"hold": -1})),
      "a step's hold=-1 raises")
check(raises(TypeError, mcrfpy.AnimationChain, (f, "x", 1.0, 1.0, None, {"loop": True})),
      "a step's keywords take only hold")
held = f.animate("x", 2.0, 1.0, hold=0.5)
check(raises(RuntimeError, held.update, 0.1), "update() cannot drive a held animation")
held.stop()

if fails:
    print("FAIL: %d" % len(fails))
    sys.exit(1)
print("PASS")
sys.exit(0)
