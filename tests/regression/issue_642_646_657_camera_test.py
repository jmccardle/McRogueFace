"""#642 screen_to_world returns real all-negative hits; #646 ctor validates like the setters;
#657 orbit_camera is degrees, around the current target, behind a heading."""
import math
import sys
import mcrfpy

NAN = float("nan")
fails = []


def check(cond, msg):
    if not cond:
        fails.append(msg)
        print("FAIL:", msg)


def raises(exc, fn, msg):
    try:
        fn()
    except exc:
        return
    except Exception as e:
        check(False, "%s: raised %s, wanted %s" % (msg, type(e).__name__, exc.__name__))
        return
    check(False, "%s: did not raise" % msg)


# --- #642
vp = mcrfpy.Viewport3D(pos=(0, 0), size=(320, 240), camera_pos=(-10, 5, -10), camera_target=(-5, -2, -5))
hit = vp.screen_to_world(160, 120, y_plane=-2)
check(hit is not None, "all-negative hit reported as a miss")
if hit is not None:
    check(all(c < 0 for c in hit), "hit not all negative: %r" % (hit,))
    check(abs(hit[1] + 2.0) < 1e-3 and abs(hit[0] + 5.0) < 0.05 and abs(hit[2] + 5.0) < 0.05,
          "wrong hit point %r" % (hit,))
vp.camera_pos = (-10, 5, -10)
vp.camera_target = (-20, 20, -20)  # looking up, away from the plane
check(vp.screen_to_world(160, 120, y_plane=-2) is None, "ray pointing away must be None")

# --- #646
for bad in (5, "ab", (1,), (1, 2, 3), (1.5, 2), (0, 240), (320, -1), (None, 2)):
    def make(b=bad): return mcrfpy.Viewport3D(render_resolution=b)
    def setit(b=bad):
        v = mcrfpy.Viewport3D()
        v.render_resolution = b
    for fn, what in ((make, "ctor"), (setit, "setter")):
        try:
            fn()
        except (TypeError, ValueError):
            pass
        else:
            check(False, "render_resolution %r accepted by %s" % (bad, what))
check(mcrfpy.Viewport3D(render_resolution=[160, 120]).render_resolution == (160, 120), "list res")
for name in ("camera_pos", "camera_target"):
    for bad in ((1, 2), "xyz", 5, (1, 2, "a"), (1, 2, NAN)):
        def make(b=bad, n=name): return mcrfpy.Viewport3D(**{n: b})
        def setit(b=bad, n=name): setattr(mcrfpy.Viewport3D(), n, b)
        errs = []
        for fn in (make, setit):
            try:
                fn()
                errs.append(None)
            except (TypeError, ValueError) as e:
                errs.append((type(e), str(e)))
        check(errs[0] is not None and errs[0] == errs[1], "%s %r ctor/setter differ: %r" % (name, bad, errs))

# --- #657
vp = mcrfpy.Viewport3D(camera_target=(3, 1, 4))
vp.orbit_camera(0, 10, 5)
p = vp.camera_pos
check(abs(p[0] - 3) < 1e-4 and abs(p[1] - 6) < 1e-4 and abs(p[2] + 6) < 1e-4, "angle 0: %r" % (p,))
check(vp.camera_target == (3.0, 1.0, 4.0), "target moved: %r" % (vp.camera_target,))
vp.orbit_camera(90, 10, 5)
p = vp.camera_pos
check(abs(p[0] + 7) < 1e-3 and abs(p[2] - 4) < 1e-3, "angle 90: %r" % (p,))
vp.orbit_camera(angle=180)
p = vp.camera_pos
check(abs(p[0] - 3) < 1e-3 and abs(p[1] - 6) < 1e-3 and abs(p[2] - 14) < 1e-3, "defaults, 180: %r" % (p,))
# Behind an entity: matches follow()
vp2 = mcrfpy.Viewport3D()
e = mcrfpy.Entity3D(pos=(2, 0), rotation=30.0)
vp2.entities.append(e)
vp2.follow(e, 10, 5)
want = vp2.camera_pos
vp2.orbit_camera(e.rotation, 10, 5)
got = vp2.camera_pos
check(all(abs(a - b) < 1e-3 for a, b in zip(want[::2], got[::2])), "orbit vs follow xz: %r %r" % (want, got))
for bad in (NAN, float("inf")):
    raises(ValueError, lambda b=bad: vp.orbit_camera(b), "orbit angle %r" % bad)
    raises(ValueError, lambda b=bad: vp.orbit_camera(0, b, 5), "orbit distance %r" % bad)
    raises(ValueError, lambda b=bad: vp.orbit_camera(0, 10, b), "orbit height %r" % bad)

# Billboard.theta/phi are degrees: 90 degrees of theta turns the front from +Z to +X
bb = mcrfpy.Billboard(facing="fixed")
bb.theta = 90.0
check(bb.theta == 90.0, "theta stored as given")

print("FAIL" if fails else "PASS")
sys.exit(1 if fails else 0)
