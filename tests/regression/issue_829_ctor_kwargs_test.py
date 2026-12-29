"""#829: Sound() reads its keywords; Mouse() cannot be constructed."""
import sys
import mcrfpy

SFX = "assets/sfx/splat1.ogg"

s = mcrfpy.Sound(SFX, volume=50)
assert s.volume == 50, s.volume
s = mcrfpy.Sound(SFX, volume=20, loop=True, pitch=2.0)
assert (s.volume, s.loop, s.pitch) == (20, True, 2.0), (s.volume, s.loop, s.pitch)
assert mcrfpy.Sound(SFX).volume == 100

# a bad value raises exactly as assigning the property does
ref = mcrfpy.Sound(SFX)
for kw, bad in (("pitch", 0.0), ("pitch", 1000.0), ("volume", "loud")):
    try:
        setattr(ref, kw, bad)
        raise AssertionError(f"setter accepted {kw}={bad!r}")
    except AssertionError:
        raise
    except Exception as e:
        want = type(e)
    try:
        mcrfpy.Sound(SFX, **{kw: bad})
        raise AssertionError(f"Sound({kw}={bad!r}) did not raise")
    except AssertionError:
        raise
    except Exception as e:
        assert type(e) is want, (kw, bad, type(e), want)

try:
    mcrfpy.Sound(SFX, bogus=1)
    raise AssertionError("unknown keyword accepted")
except TypeError:
    pass

for args, kw in (((), {}), ((), {"anything": 1})):
    try:
        mcrfpy.Mouse(*args, **kw)
        raise AssertionError("Mouse() constructed")
    except TypeError:
        pass

m = mcrfpy.mouse
assert type(m) is mcrfpy.Mouse
assert m.visible is True and m.grabbed is False
m.visible = False
assert m.visible is False
m.visible = True
print("PASS")
sys.exit(0)
