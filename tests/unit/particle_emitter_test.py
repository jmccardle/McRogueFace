#!/usr/bin/env python3
"""#107: mcrfpy.ParticleEmitter (2D first slice).

Spawning and count over time, the max_particles cap, lifetime expiry, burst, start/stop/clear,
determinism for one seed, fail-early property validation, composition in scenes and frames,
and a headless screenshot smoke test (pixels, alpha and additive blending).
"""
import os
import sys
import tempfile

import mcrfpy
from mcrfpy import automation

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "regression"))
import _png  # noqa: E402

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)
        print("FAIL:", msg)


def raises(exc, fn, msg):
    try:
        fn()
    except exc:
        return
    except Exception as e:  # noqa: BLE001
        check(False, f"{msg}: expected {exc.__name__}, got {type(e).__name__}: {e}")
        return
    check(False, f"{msg}: expected {exc.__name__}, nothing raised")


scene = mcrfpy.Scene("particles")
mcrfpy.current_scene = scene


def steps(n, dt=0.1):
    for _ in range(n):
        mcrfpy.step(dt)


# --- defaults and constructor round trip -------------------------------------------------
d = mcrfpy.ParticleEmitter()
check(isinstance(d, mcrfpy.Drawable), "ParticleEmitter is a Drawable")
check(d.particle_count == 0 and d.emitting is True, "default: empty and emitting")
check(d.rate == 10.0 and d.lifetime == (1.0, 1.0) and d.max_particles == 1000, "default rate/lifetime/cap")
check(d.blend == "alpha" and d.texture is None and d.sprite_index == 0, "default blend/texture")
check(isinstance(d.seed, int) and 0 <= d.seed < 2**32, "an unseeded emitter reports the seed it uses")
d.stop()

e = mcrfpy.ParticleEmitter(pos=(100, 50), rate=100, lifetime=(0.5, 1.0), velocity_min=(-10, -20),
                           velocity_max=(10, -5), acceleration=(0, 30), color_start=(255, 0, 0, 255),
                           color_end=(0, 0, 255, 0), size_start=8, size_end=2, max_particles=500,
                           seed=42, blend="add", name="sparks", z_index=3)
check((e.x, e.y) == (100.0, 50.0) and e.rate == 100.0, "pos and rate round trip")
check(e.lifetime == (0.5, 1.0), "lifetime range round trip")
check((e.velocity_min.x, e.velocity_min.y, e.velocity_max.x, e.velocity_max.y) == (-10, -20, 10, -5), "velocity box")
check((e.acceleration.x, e.acceleration.y) == (0, 30), "acceleration")
c0, c1 = e.color_start, e.color_end
check((c0.r, c0.g, c0.b, c0.a) == (255, 0, 0, 255) and (c1.r, c1.g, c1.b, c1.a) == (0, 0, 255, 0), "colors")
check((e.size_start, e.size_end, e.max_particles, e.seed, e.blend) == (8.0, 2.0, 500, 42, "add"), "scalars")
check(e.name == "sparks" and e.z_index == 3, "shared drawable kwargs")
check("ParticleEmitter" in repr(e) and "seed=42" in repr(e), "repr")
e.stop()

# --- spawning and count over time ---------------------------------------------------------
a = mcrfpy.ParticleEmitter(pos=(10, 10), rate=100, lifetime=1.0, seed=1)
scene.children.append(a)
check(scene.children[0] is a, "identity through the scene's children")
counts = []
for _ in range(5):
    mcrfpy.step(0.1)
    counts.append(a.particle_count)
check(counts == [10, 20, 30, 40, 50], f"rate 100/s over 0.1 s steps gives 10 per step, got {counts}")

# an emitter that is in no scene still simulates (documented v1 rule)
loose = mcrfpy.ParticleEmitter(rate=50, lifetime=10.0, seed=2)
steps(2)
check(loose.particle_count == 10, f"unattached emitter ticks, got {loose.particle_count}")
loose.stop()

# fractional emission accumulates across steps: 25/s at 0.1 s = 2.5 per step
f = mcrfpy.ParticleEmitter(rate=25, lifetime=100.0, seed=3)
steps(4)
check(f.particle_count == 10, f"fractional emission accumulates, got {f.particle_count}")
f.stop()

# --- lifetime expiry ----------------------------------------------------------------------
steps(15)   # a: 2.0 s in total, lifetime 1.0 s -> steady state
steady = a.particle_count
check(90 <= steady <= 100, f"steady state is about rate * lifetime, got {steady}")
check(all(p[4] < p[5] for p in a.particles()), "no live particle is past its lifetime")
a.stop()
check(a.emitting is False, "stop() turns emission off")
steps(5)
check(0 < a.particle_count < steady, "stopped emitter: particles keep ageing and expiring")
steps(6)
check(a.particle_count == 0, f"every particle expires after its lifetime, got {a.particle_count}")
a.start()
steps(1)
check(a.emitting is True and a.particle_count == 10, "start() resumes emission")
a.stop()
a.clear()
check(a.particle_count == 0, "clear() removes every particle")

# --- max_particles cap --------------------------------------------------------------------
cap = mcrfpy.ParticleEmitter(rate=1000, lifetime=100.0, max_particles=64, seed=4)
steps(5)
check(cap.particle_count == 64, f"emission stops at max_particles, got {cap.particle_count}")
check(cap.burst(10) == 0 and cap.particle_count == 64, "burst at the cap emits nothing and says so")
cap.max_particles = 16
check(cap.particle_count == 16, "lowering max_particles removes the excess")
cap.stop()

# --- burst --------------------------------------------------------------------------------
b = mcrfpy.ParticleEmitter(pos=(5, 6), rate=0, lifetime=0.35, max_particles=100, seed=5,
                           velocity_min=(10, 0), velocity_max=(10, 0), acceleration=(0, 100))
check(b.burst(30) == 30 and b.particle_count == 30, "burst(n) emits n at once")
check(all(p[:2] == (5.0, 6.0) and p[4] == 0.0 for p in b.particles()), "a burst is born at pos with age 0")
check(b.burst(count=90) == 70 and b.particle_count == 100, "burst returns how many fit under the cap")
mcrfpy.step(0.1)
x, y, vx, vy, age, life = b.particles()[0]
check(abs(x - 6.0) < 1e-4 and abs(vy - 10.0) < 1e-4 and abs(y - 7.0) < 1e-4,
      f"velocity and acceleration integrate over dt, got {(x, y, vx, vy)}")
steps(3)
check(b.particle_count == 0, "burst particles expire (rate 0 emits nothing more)")
moved = mcrfpy.ParticleEmitter(pos=(0, 0), rate=0, lifetime=5.0, seed=6)
moved.burst(1)
moved.pos = (50, 50)
moved.burst(1)
check(sorted(p[:2] for p in moved.particles()) == [(0.0, 0.0), (50.0, 50.0)],
      "particles live in the parent's space: moving the emitter does not move them")

# --- determinism --------------------------------------------------------------------------
def run(seed):
    em = mcrfpy.ParticleEmitter(pos=(40, 40), rate=180, lifetime=(0.2, 0.9), velocity_min=(-60, -90),
                                velocity_max=(60, 10), acceleration=(0, 120), max_particles=120, seed=seed)
    trace = []
    for i in range(20):
        if i == 7:
            em.burst(15)
        mcrfpy.step(0.05)
        trace.append(em.particle_count)
    out = (trace, em.particles())
    em.stop()
    em.clear()
    return out

r1, r2, r3 = run(1234), run(1234), run(1235)
check(r1 == r2, "same seed, same steps: identical counts and particle state")
check(r1[1] != r3[1], "a different seed gives different particles")
rs = mcrfpy.ParticleEmitter(rate=0, lifetime=(0.1, 5.0), seed=9)
rs.burst(4)
first = rs.particles()
rs.clear()
rs.seed = 9
rs.burst(4)
check(rs.particles() == first, "assigning seed restarts the sequence")

# --- validation: bad values fail early ----------------------------------------------------
E = mcrfpy.ParticleEmitter
v = E(rate=0)
raises(ValueError, lambda: E(rate=-1), "negative rate")
raises(ValueError, lambda: E(rate=float("nan")), "nan rate")
raises(TypeError, lambda: E(rate="fast"), "str rate")
raises(ValueError, lambda: E(lifetime=0), "zero lifetime")
raises(ValueError, lambda: E(lifetime=-1.0), "negative lifetime")
raises(ValueError, lambda: E(lifetime=(2.0, 1.0)), "lifetime max < min")
raises(ValueError, lambda: E(lifetime=(1.0, 2.0, 3.0)), "lifetime triple")
raises(ValueError, lambda: E(lifetime=float("inf")), "infinite lifetime")
raises(TypeError, lambda: E(lifetime=None), "lifetime None")
raises(ValueError, lambda: E(size_start=-1), "negative size_start")
raises(ValueError, lambda: E(size_end=-0.5), "negative size_end")
raises(ValueError, lambda: E(max_particles=0), "max_particles 0")
raises(ValueError, lambda: E(max_particles=10**9), "max_particles too large")
raises(TypeError, lambda: E(max_particles=1.5), "float max_particles")
raises(ValueError, lambda: E(seed=-1), "negative seed")
raises(ValueError, lambda: E(seed=2**32), "seed too large")
raises(TypeError, lambda: E(seed="x"), "str seed")
raises(ValueError, lambda: E(blend="multiply"), "unknown blend")
raises(TypeError, lambda: E(blend=1), "non-str blend")
raises(TypeError, lambda: E(texture="nope"), "texture of the wrong type")
raises(ValueError, lambda: E(sprite_index=-1), "negative sprite_index")
raises(TypeError, lambda: E(velocity_min=5), "scalar velocity")
raises(ValueError, lambda: E(velocity_max=(float("nan"), 0)), "nan velocity")
raises((TypeError, ValueError), lambda: E(color_start=(1, 2)), "bad color")
raises(TypeError, lambda: E(bogus=1), "unknown kwarg")
raises(ValueError, lambda: v.burst(-1), "negative burst")
raises(TypeError, lambda: v.burst(1.5), "float burst")
raises(AttributeError, lambda: setattr(v, "particle_count", 3), "particle_count is read-only")
raises(AttributeError, lambda: setattr(v, "emitting", False), "emitting is read-only")
raises(ValueError, lambda: setattr(v, "rate", -5), "rate setter")
check(v.rate == 0.0, "a rejected assignment leaves the value unchanged")
tex = mcrfpy.default_texture
if tex is not None:
    t = E(texture=tex, sprite_index=1, rate=0)
    check(t.texture is tex and t.sprite_index == 1, "texture round trip")
    raises(ValueError, lambda: setattr(t, "sprite_index", 10**7), "sprite_index beyond the sheet")
    t.texture = None
    check(t.texture is None, "texture can be cleared")

# --- composition and rendering ------------------------------------------------------------
shots = tempfile.mkdtemp(prefix="mcrf_particles_")
scene2 = mcrfpy.Scene("particles_draw")
mcrfpy.current_scene = scene2
W, H = 200, 150
bg = mcrfpy.Frame(pos=(0, 0), size=(W, H), fill_color=(0, 0, 0, 255))
scene2.children.append(bg)


def shot(name):
    path = os.path.join(shots, name)
    check(automation.screenshot(path) is True, f"screenshot {name} written")
    return _png.read_png(path, W, H)


def px(img, x, y):
    w, h, ch, data = img
    i = (y * w + x) * ch
    return tuple(data[i:i + 3])


empty = shot("empty.png")
check(px(empty, 50, 50) == (0, 0, 0), "background is black before any particle")

# one still particle: a 20 px red square centred on the emitter, inside a Frame at (10, 20)
holder = mcrfpy.Frame(pos=(10, 20), size=(150, 100), fill_color=(0, 0, 0, 0))
scene2.children.append(holder)
red = mcrfpy.ParticleEmitter(pos=(40, 30), rate=0, lifetime=100.0, size_start=20, size_end=20,
                             color_start=(255, 0, 0, 255), color_end=(255, 0, 0, 255), seed=1, parent=holder)
check(red.parent is holder and holder.children[0] is red, "parent= attaches to a Frame")
red.burst(1)
img = shot("one.png")
check(px(img, 50, 50) == (255, 0, 0), f"particle drawn at parent offset + pos, got {px(img, 50, 50)}")
check(px(img, 42, 42) == (255, 0, 0) and px(img, 58, 58) == (255, 0, 0), "quad covers size_start pixels")
check(px(img, 38, 50) == (0, 0, 0) and px(img, 62, 50) == (0, 0, 0), "and nothing outside it")
b0 = red.bounds
check(abs(b0[0].x - 30) < 1e-3 and abs(b0[1].x - 20) < 1e-3, f"bounds cover the particles, got {b0}")

# additive blending: red + green over the same pixels is yellow; alpha blending replaces
green = mcrfpy.ParticleEmitter(pos=(40, 30), rate=0, lifetime=100.0, size_start=10, size_end=10,
                               color_start=(0, 255, 0, 255), color_end=(0, 255, 0, 255), seed=1,
                               blend="add", parent=holder, z_index=1)
green.burst(1)
img = shot("add.png")
check(px(img, 50, 50) == (255, 255, 0), f"additive blend sums colors, got {px(img, 50, 50)}")
green.blend = "alpha"
img = shot("alpha.png")
check(px(img, 50, 50) == (0, 255, 0), f"alpha blend draws over, got {px(img, 50, 50)}")

# opacity and visible apply to the whole batch
green.visible = False
red.opacity = 0.5
img = shot("half.png")
check(120 <= px(img, 50, 50)[0] <= 135, f"opacity scales particle alpha, got {px(img, 50, 50)}")
red.visible = False
img = shot("hidden.png")
check(px(img, 50, 50) == (0, 0, 0), "an invisible emitter draws nothing")

# a busy emitter renders, and a repeat shot without a step is identical (render is pure)
busy = mcrfpy.ParticleEmitter(pos=(100, 75), rate=400, lifetime=(0.3, 0.8), velocity_min=(-80, -80),
                              velocity_max=(80, 80), color_start=(255, 200, 50, 255),
                              color_end=(255, 0, 0, 0), size_start=6, size_end=1, seed=77, blend="add")
scene2.children.append(busy)
steps(10, 0.05)
n = busy.particle_count
s1, s2 = shot("busy1.png"), shot("busy2.png")
check(n > 100, f"busy emitter has particles, got {n}")
check(busy.particle_count == n, "a screenshot does not advance the simulation")
check(s1[3] == s2[3], "two shots without a step are identical")
lit = sum(1 for y in range(0, H, 2) for x in range(0, W, 2) if px(s1, x, y) != (0, 0, 0))
check(lit > 50, f"busy emitter lights pixels, got {lit}")
mcrfpy.step(0.05)
check(shot("busy3.png")[3] != s1[3], "the picture changes after a step")

if failures:
    print(f"{len(failures)} FAILURE(S)")
    sys.exit(1)
print("PASS")
sys.exit(0)
