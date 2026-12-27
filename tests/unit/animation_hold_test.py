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
clock_us = 0          # the engine's animation clock: the sum of each step's dt rounded to us


def step(n=1, dt=DT):
    global clock, clock_us
    for _ in range(n):
        mcrfpy.step(dt)
        clock += dt
        clock_us += round(dt * 1e6)


def hold_us(h):
    return round(h * 1e6)


def sample_us(now_us, h):
    """The clock time a held animation shows at `now_us`: the last whole multiple of h."""
    return now_us // hold_us(h) * hold_us(h)


def boundary_frames(first_us, n, h, dt_us=15625):
    """Frame numbers 1..n (frame k is at first_us + k*dt_us) whose clock crosses a multiple of h
    that frame 0 (first_us) had not."""
    return [k for k in range(1, n + 1)
            if (first_us + k * dt_us) // hold_us(h) > (first_us + (k - 1) * dt_us) // hold_us(h)]


def held_value(start_us, dur, h, now_us, v0, v1):
    """Linear (LINEAR easing) value of a held animation: sampled at the last multiple of h,
    never before its own start, and exactly v1 once the duration is over."""
    if now_us - start_us >= round(dur * 1e6):
        return v1
    t = max(sample_us(now_us, h), start_us) - start_us
    return v0 + (v1 - v0) * t / (dur * 1e6)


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
start_us = clock_us
s.animate("sprite_index", [0, 1, 2, 3, 4], 1.0, hold=0.5)
fr = frame()
fr.fill_color = mcrfpy.Color(0, 0, 0, 255)
fr.animate("fill_color", (200, 0, 0, 255), 1.0, hold=0.5)
fr.animate("pos", (64.0, 32.0), 1.0, hold=0.5)
idx, reds, poss, nows = [], [], [], []
for _ in range(63):
    step()
    idx.append(s.sprite_index)
    reds.append(fr.fill_color.r)
    poss.append((fr.pos.x, fr.pos.y))
    nows.append(clock_us)
bf = boundary_frames(start_us, 63, 0.5)
for name, series in (("sprite_index", idx), ("Color", reds), ("Vector", poss)):
    ch = [k for k in range(1, 63) if series[k] != series[k - 1]]       # series[k] is frame k+1
    ch = [k + 1 for k in ch]
    # a change happens on a boundary frame, and every boundary strictly inside the run that
    # moves the value does change it (frame 1 is compared with the start value)
    expect = [k for k in bf if k > 1 and series[k - 1] != series[k - 2]]
    check(ch == expect and len(ch) >= 1, "%s changes exactly on the boundary frames %r (got %r)" % (name, bf, ch))
exp_r = [round(200 * (max(sample_us(n_, 0.5), start_us) - start_us) / 1e6) for n_ in nows]
check(all(abs(r - e) <= 1 for r, e in zip(reds, exp_r)), "Color value is the sample at the last boundary")
exp_p = [(64.0 * (max(sample_us(n_, 0.5), start_us) - start_us) / 1e6,
          32.0 * (max(sample_us(n_, 0.5), start_us) - start_us) / 1e6) for n_ in nows]
check(all(abs(p_[0] - e[0]) < 1e-3 and abs(p_[1] - e[1]) < 1e-3 for p_, e in zip(poss, exp_p)),
      "Vector value is the sample at the last boundary")
check(len(set(idx)) >= 2 and idx == sorted(idx), "sprite_index steps through the list in order (%r)" % sorted(set(idx)))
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
step(3)                               # start off the hold grid
chain.start()
c0 = clock_us
xs, ys, ws = [], [], []
for _ in range(100):
    step()
    xs.append(f.x)
    ys.append(f.y)
    ws.append(f.w)
# step 1 runs c0..c0+0.5 s at hold 0.125; step 2 the next 0.5 s at its own 0.25; step 3 (the
# nested chain, inheriting 0.125) the next. Each starts the frame the last ends (whole frames).
s1, s2, s3 = c0, c0 + 500000, c0 + 1000000
exp_x = [held_value(s1, 0.5, 0.125, c0 + (k + 1) * 15625, 0.0, 100.0) for k in range(100)]
exp_y = [0.0 if c0 + (k + 1) * 15625 < s2 else
         held_value(s2, 0.5, 0.25, c0 + (k + 1) * 15625, 0.0, 100.0) for k in range(100)]
exp_w = [10.0 if c0 + (k + 1) * 15625 < s3 else
         held_value(s3, 0.5, 0.125, c0 + (k + 1) * 15625, 10.0, 50.0) for k in range(100)]
exp_x = [100.0 if c0 + (k + 1) * 15625 >= s2 else v for k, v in enumerate(exp_x)]
exp_y = [100.0 if c0 + (k + 1) * 15625 >= s3 else v for k, v in enumerate(exp_y)]
def first_diff(got, exp):
    return next(((k + 1, g, e) for k, (g, e) in enumerate(zip(got, exp)) if abs(g - e) > 1e-3), None)
check(first_diff(xs, exp_x) is None, "first step (inherits 0.125): every frame is the sample (%r)" % (first_diff(xs, exp_x),))
check(first_diff(ys, exp_y) is None, "second step (own hold 0.25): every frame is the sample (%r)" % (first_diff(ys, exp_y),))
check(first_diff(ws, exp_w) is None, "nested chain inherits 0.125: every frame is the sample (%r)" % (first_diff(ws, exp_w),))
ychg = [k + 1 for k in range(1, 100) if ys[k] != ys[k - 1]]
exp_ychg = [k + 1 for k in range(1, 100) if exp_y[k] != exp_y[k - 1]]
check(ychg == exp_ychg and len(ychg) == 2 and ychg[1] == 64, "second step changes on the 0.25 grid, then lands at its end (%r, %r)" % (ychg, exp_ychg))
wchg = [k + 1 for k in range(1, 100) if ws[k] != ws[k - 1]]
exp_wchg = [k + 1 for k in range(1, 100) if exp_w[k] != exp_w[k - 1]]
check(wchg == exp_wchg and len(wchg) == 4 and wchg[1] - wchg[0] == 8 and wchg[2] - wchg[1] == 8,
      "nested chain changes every 8 frames, then lands (%r, %r)" % (wchg, exp_wchg))
check(f.x == 100.0 and f.y == 100.0 and f.w == 50.0, "each step ends exactly on its value")

# a group passes it on too
g = frame()
grp = mcrfpy.AnimationGroup((g, "x", 64.0, 1.0), (g, "y", 64.0, 1.0), hold=0.25).start()
g0 = clock_us
gx = []
for _ in range(63):
    step()
    gx.append((g.x, g.y))
exp_g = [held_value(g0, 1.0, 0.25, g0 + (k + 1) * 15625, 0.0, 64.0) for k in range(63)]
check(all(abs(a_[0] - e) < 1e-3 and abs(a_[1] - e) < 1e-3 for a_, e in zip(gx, exp_g)),
      "a group's steps hold: every frame is the sample at the last 0.25 boundary")
gchg = [k + 1 for k in range(1, 63) if gx[k] != gx[k - 1]]
check(gchg == boundary_frames(g0, 63, 0.25)[0:0] + [k for k in boundary_frames(g0, 63, 0.25) if k > 1] and len(gchg) >= 3,
      "a group changes on the 0.25 boundary frames (%r)" % gchg)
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
pchg = [i + 1 for i in range(1, 64) if poses[i] != poses[i - 1]]
check(pchg == [8, 16, 24, 32, 40, 48, 56, 64],
      "bone chain at 8 Hz: the pose changes on every 8th frame, no other (%r)" % pchg)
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

# --- a looping plain animation: sampled at boundaries on a loop timeline from its start ---
step(3)
lp = frame()
l0 = clock_us
la = lp.animate("x", 16.0, 0.5, hold=0.125, loop=True)
lxs = []
for _ in range(80):
    step()
    lxs.append(lp.x)
la.stop()
def loop_value(now):
    local = sample_us(now, 0.125) - l0
    if local <= 0:
        return 0.0
    return 16.0 * (local % 500000) / 500000
exp_l = [loop_value(l0 + (k + 1) * 15625) for k in range(80)]
check(first_diff(lxs, exp_l) is None, "looping hold: every frame is the sample of the loop timeline (%r)" % (first_diff(lxs, exp_l),))
lchg = [k + 1 for k in range(1, 80) if lxs[k] != lxs[k - 1]]
check(lchg == [5, 13, 21, 29, 37, 45, 53, 61, 69, 77], "looping hold changes every 8th frame, across the wrap (%r)" % lchg)

# --- a queued held animation: the second starts when the first ends, on the same grid ---
step(3)
qf = frame()
q0 = clock_us
qf.animate("x", 16.0, 0.25, hold=0.125)
qf.animate("x", 32.0, 0.5, hold=0.125, conflict_mode="queue")
qxs = []
for _ in range(60):
    step()
    qxs.append(qf.x)
def queue_value(now):
    if now - q0 < 250000:
        return held_value(q0, 0.25, 0.125, now, 0.0, 16.0)
    return held_value(q0 + 250000, 0.5, 0.125, now, 16.0, 32.0)
exp_q = [queue_value(q0 + (k + 1) * 15625) for k in range(60)]
check(first_diff(qxs, exp_q) is None, "queued held animation: every frame is the sample (%r)" % (first_diff(qxs, exp_q),))
qchg = [k + 1 for k in range(1, 60) if qxs[k] != qxs[k - 1]]
exp_qchg = [k + 1 for k in range(1, 60) if exp_q[k] != exp_q[k - 1]]
check(qchg == exp_qchg and 16 in qchg and 48 in qchg and len(qchg) == 8,
      "queued: changes on the grid, handover at frame 16, end at 48 (%r, %r)" % (qchg, exp_qchg))

# --- a held sprite_index frame list: index = floor(t * (n - 1)) of the held sample ---
step(3)
sp = mcrfpy.Sprite(pos=(0, 0))
p0 = clock_us
sp.animate("sprite_index", [0, 1, 2, 3, 4, 5, 6, 7], 0.5, hold=0.125)
sidx = []
for _ in range(40):
    step()
    sidx.append(sp.sprite_index)
def frame_index(now):
    if now - p0 >= 500000:
        return 7
    t = max(sample_us(now, 0.125), p0) - p0
    return int(t / 500000 * 7)
exp_s = [frame_index(p0 + (k + 1) * 15625) for k in range(40)]
check(sidx[:32] == exp_s[:32] and sidx[31] == 7, "held frame list: the index at the last boundary (%r vs %r)" % (sidx[:32], exp_s[:32]))
schg = [k + 1 for k in range(1, 40) if sidx[k] != sidx[k - 1]]
check(schg == [k for k in range(2, 33) if exp_s[k - 1] != exp_s[k - 2]] and len(schg) >= 3,
      "held frame list changes only where the sampled index does (%r)" % schg)

# --- validation ---
f = frame()
for bad in (0, 0.0, -0.1, float("nan"), float("inf"), float("-inf")):
    check(raises(ValueError, f.animate, "x", 1.0, 1.0, hold=bad), "hold=%r raises ValueError" % bad)
check(raises(ValueError, f.animate, "x", 1.0, 1.0, hold=1e-9), "a hold under a microsecond raises")
check(raises(TypeError, f.animate, "x", 1.0, 1.0, hold="fast"), "hold='fast' raises TypeError")
check(raises(TypeError, f.animate, "x", 1.0, 1.0, hold=True), "hold=True raises TypeError (not 1 s)")
check(raises(TypeError, mcrfpy.AnimationChain, (f, "x", 1.0, 1.0), hold=False), "chain hold=False raises TypeError")
check(raises(TypeError, mcrfpy.AnimationChain, (f, "x", 1.0, 1.0, None, {"hold": True})),
      "a step's hold=True raises TypeError")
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
