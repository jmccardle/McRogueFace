"""#609 / #607 / #582 follow-up: 3D values that cannot draw raise when they are given.

- Scale (Entity3D.scale / scale_x/y/z / constructor, Viewport3D.add_mesh(scale=),
  Billboard.scale): zero, negative or non-finite -> ValueError. (Zero collapsed the model; a
  negative factor turned it inside out and lit it from behind.)
- Non-finite angles and positions -> ValueError: Entity3D.rotation (setter and constructor),
  world_x/y/z, Billboard.pos/theta/phi/opacity, add_mesh(pos=).
- Viewport3D.fov in (0, 180); fog_near / fog_far finite (independent: far <= near is a hard
  edge at fog_near). Constructor and setters alike.
- animate() to an end value assigning would refuse raises at animate() time: near_clip past
  far_clip used to stop silently at the last frame that was still valid.
- Billboard.sprite_index outside 0..texture.sprite_count-1 -> IndexError, in the setter, the
  constructor, and when a texture assignment would leave the current index out of range.
- Billboard.opacity, like a 2D drawable's, is clamped to [0, 1].
"""
import math
import sys

import mcrfpy

failures = []
NAN, INF = float("nan"), float("inf")


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def raises(exc, fn, msg):
    try:
        fn()
    except exc as e:
        check(True, "%s -> %s: %s" % (msg, exc.__name__, e))
    except Exception as e:
        check(False, "%s (raised %r, wanted %s)" % (msg, e, exc.__name__))
    else:
        check(False, msg + " (did not raise)")


def setattr_(obj, name, value):
    return lambda: setattr(obj, name, value)


# --- scale ---
e = mcrfpy.Entity3D(pos=(0, 0))
for bad in (0, -1.0, NAN, INF, (1, 0, 1), (1, -2, 1), (1, NAN, 1)):
    raises(ValueError, setattr_(e, "scale", bad), "Entity3D.scale = %r" % (bad,))
    raises(ValueError, lambda b=bad: mcrfpy.Entity3D(pos=(0, 0), scale=b), "Entity3D(scale=%r)" % (bad,))
for name in ("scale_x", "scale_y", "scale_z"):
    for bad in (0.0, -1.0, NAN):
        raises(ValueError, setattr_(e, name, bad), "Entity3D.%s = %r" % (name, bad))
raises(ValueError, lambda: e.animate("scale", 0.0, 0.5), "Entity3D.animate('scale', 0)")
raises(ValueError, lambda: e.animate("scale_y", -1.0, 0.5), "Entity3D.animate('scale_y', -1)")
e.scale = (1, 2, 3)
check(e.scale_y == 2.0, "a valid (sx, sy, sz) scale still assigns")
check(e.scale_x == 1.0, "and the scale was not changed by a rejected one")

vp = mcrfpy.Viewport3D(pos=(0, 0), size=(80, 60))
m = mcrfpy.Model3D.cube(1.0)
for bad in (0, -1.0, NAN, (1, 0, 1), (-1, 1, 1)):
    raises(ValueError, lambda b=bad: vp.add_mesh("l", m, (0, 0, 0), scale=b), "add_mesh(scale=%r)" % (bad,))
raises(ValueError, lambda: vp.add_mesh("l", m, (0, NAN, 0)), "add_mesh(pos with NaN)")
check(isinstance(vp.add_mesh("l", m, (0, 0, 0), scale=(1, 2, 1)), mcrfpy.MeshInstance), "add_mesh with a valid scale")

# --- angles / positions ---
for bad in (NAN, INF):
    raises(ValueError, setattr_(e, "rotation", bad), "Entity3D.rotation = %r" % bad)
    raises(ValueError, lambda b=bad: mcrfpy.Entity3D(pos=(0, 0), rotation=b), "Entity3D(rotation=%r)" % bad)
    for name in ("world_x", "world_y", "world_z"):
        raises(ValueError, setattr_(e, name, bad), "Entity3D.%s = %r" % (name, bad))

# --- Viewport3D camera / fog ---
for bad in (0.0, -10.0, 180.0, 200.0, NAN):
    raises(ValueError, setattr_(vp, "fov", bad), "Viewport3D.fov = %r" % bad)
raises(ValueError, lambda: mcrfpy.Viewport3D(fov=0.0), "Viewport3D(fov=0)")
raises(ValueError, lambda: vp.animate("fov", 190.0, 0.5), "animate('fov', 190)")
vp.fov = 90.0
check(vp.fov == 90.0, "a valid fov assigns")

vp.fog_near, vp.fog_far = 10.0, 100.0
raises(ValueError, setattr_(vp, "fog_far", INF), "fog_far = inf")
raises(ValueError, setattr_(vp, "fog_near", NAN), "fog_near = nan")
check((vp.fog_near, vp.fog_far) == (10.0, 100.0), "rejected fog values changed nothing")
# The two ends are independent (set one at a time, so no ordering rule): moving the whole range
# up or down works in either assignment order, and far <= near is a hard edge, not an error.
vp.fog_near, vp.fog_far = 500.0, 600.0
check((vp.fog_near, vp.fog_far) == (500.0, 600.0), "fog range moved up, near first")
vp.fog_near, vp.fog_far = 1.0, 2.0
check((vp.fog_near, vp.fog_far) == (1.0, 2.0), "fog range moved down, near first")
vp.fog_far = 1.0
check(vp.fog_far == 1.0, "fog_far == fog_near is accepted (hard edge at fog_near)")
check(mcrfpy.Viewport3D(fog_near=50.0, fog_far=50.0).fog_far == 50.0, "Viewport3D(fog_near == fog_far)")
vp.fog_near, vp.fog_far = 10.0, 100.0

# The reviewer's case: animate near_clip past far_clip
check(vp.far_clip == 100.0, "far_clip default 100")
raises(ValueError, lambda: vp.animate("near_clip", 200.0, 0.5), "animate('near_clip', 200) with far_clip 100")
raises(ValueError, lambda: vp.animate("far_clip", 0.01, 0.5), "animate('far_clip', below near_clip)")
raises(ValueError, lambda: vp.animate("near_clip", 99.95, 0.5, delta=True),
       "animate('near_clip', +99.95 delta) past far_clip")
vp.animate("near_clip", 50.0, 0.1)
for _ in range(10):
    mcrfpy.step(0.02)
check(abs(vp.near_clip - 50.0) < 1e-4, "a valid near_clip animation still runs: %r" % vp.near_clip)

# --- Billboard ---
tex = mcrfpy.Texture.from_bytes(bytes([255, 0, 0, 255]) * (32 * 16), 32, 16, 16, 16)  # 2 x 1 sprites
check(tex.sprite_count == 2, "test texture has 2 sprites: %r" % tex.sprite_count)
bb = mcrfpy.Billboard(texture=tex, sprite_index=1)
for bad in (2, 13, 10 ** 6, -1, -5):
    raises(IndexError, setattr_(bb, "sprite_index", bad), "Billboard.sprite_index = %d (2 sprites)" % bad)
    raises(IndexError, lambda b=bad: mcrfpy.Billboard(texture=tex, sprite_index=b), "Billboard(sprite_index=%d)" % bad)
check(bb.sprite_index == 1, "rejected indices left sprite_index at 1")
one = mcrfpy.Texture.from_bytes(bytes([0, 255, 0, 255]) * 256, 16, 16, 16, 16)  # 1 sprite
raises(IndexError, setattr_(bb, "texture", one), "texture with 1 sprite while sprite_index is 1")
check(bb.texture is tex or bb.texture == tex, "the rejected texture was not assigned")
bb.sprite_index = 0
bb.texture = one
check(bb.sprite_index == 0, "texture assignment with a valid index works")
raises(IndexError, lambda: mcrfpy.Billboard(sprite_index=-1), "Billboard(sprite_index=-1), no texture")
check(mcrfpy.Billboard(sprite_index=7).sprite_index == 7, "no texture: any index >= 0 (untextured quad)")

for bad in (0.0, -1.0, NAN, INF):
    raises(ValueError, setattr_(bb, "scale", bad), "Billboard.scale = %r" % bad)
    raises(ValueError, lambda b=bad: mcrfpy.Billboard(scale=b), "Billboard(scale=%r)" % bad)
for name in ("theta", "phi", "opacity"):
    raises(ValueError, setattr_(bb, name, NAN), "Billboard.%s = nan" % name)
raises(ValueError, setattr_(bb, "opacity", INF), "Billboard.opacity = inf")
raises(ValueError, lambda: mcrfpy.Billboard(opacity=NAN), "Billboard(opacity=nan)")
raises(ValueError, setattr_(bb, "pos", (0, NAN, 0)), "Billboard.pos with NaN")
raises(ValueError, lambda: mcrfpy.Billboard(pos=(INF, 0, 0)), "Billboard(pos with inf)")
bb.opacity = 2.0
check(bb.opacity == 1.0, "opacity clamps to 1 like a 2D drawable's: %r" % bb.opacity)
bb.opacity = -1.0
check(bb.opacity == 0.0, "opacity clamps to 0: %r" % bb.opacity)

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
