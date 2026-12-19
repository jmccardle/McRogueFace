"""#737: Entity3D.depth_bias lets a coplanar decal win the depth test under vertex snap.

The scene: a red ground quad (a 6x6 grid of quads, triangulated one way) and a green decal
quad lying exactly on it (zero lift, triangulated as a fan around its centre, so the two
meshes interpolate depth from different triangles). Snap rounds clip-space xy to the render
grid and keeps z, which tilts each triangle's depth plane differently, so without a bias the
decal loses pixels to the ground. With depth_bias=-1 (slope-scaled polygon offset) it wins
every pixel of its footprint, at every camera angle of a sweep.

The footprint is where the decal draws when it is alone (the ground hidden): the same
rasterisation, so with the ground back the decal must cover exactly those pixels.

Also the property itself: default 0.0, round-trip, constructor kwarg, non-finite ValueError,
non-number TypeError, animatable.

Needs 3D capture in automation.screenshot() (#585 / #606).
"""
import math
import os
import sys

import mcrfpy

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "unit"))
from _vp3d_pixels import make_viewport, shot, px, check, W, H  # noqa: E402

FLAT = dict(light_color=(0, 0, 0), ambient_color=(255, 255, 255))
RED, GREEN = (255, 0, 0), (0, 255, 0)
M = mcrfpy.Model3D


def ground_model(half=3.0, n=6):
    # Faces +y: corners (x0,z0) -> (x0,z1) -> (x1,z1) wind counter-clockwise seen from above.
    verts = [(-half + 2 * half * i / n, 0.0, -half + 2 * half * j / n)
             for i in range(n + 1) for j in range(n + 1)]
    faces = []
    for i in range(n):
        for j in range(n):
            a = i * (n + 1) + j          # (x0, z0)
            b = a + 1                    # (x0, z1)
            c = b + (n + 1)              # (x1, z1)
            d = a + (n + 1)              # (x1, z0)
            faces += [(a, b, c), (a, c, d)]
    return M.from_mesh(verts, faces, face_colors=RED)


def decal_model(half=1.3):
    # A fan around the centre: no edge of it is an edge of the ground's triangles.
    verts = [(0.0, 0.0, 0.0), (-half, 0.0, -half), (-half, 0.0, half), (half, 0.0, half), (half, 0.0, -half)]
    faces = [(0, 1, 2), (0, 2, 3), (0, 3, 4), (0, 4, 1)]
    return M.from_mesh(verts, faces, face_colors=GREEN)


GROUND, DECAL = ground_model(), decal_model()
n = [0]


def render(elev_deg, azim_deg, bias, with_ground=True, dist=9.0, lift=0.0, snap=True):
    n[0] += 1
    e, a = math.radians(elev_deg), math.radians(azim_deg)
    cam = (dist * math.cos(e) * math.sin(a), dist * math.sin(e), dist * math.cos(e) * math.cos(a))
    vp = make_viewport("db%d" % n[0], cam, (0.0, 0.0, 0.0), **FLAT)
    vp.enable_vertex_snap = snap
    vp.render_resolution = (W // 2, H // 2)   # coarse snap grid: half a texel is a full pixel
    vp.add_layer("empty")
    g = mcrfpy.Entity3D(visible=with_ground)
    vp.entities.append(g)
    g.model = GROUND
    d = mcrfpy.Entity3D()
    vp.entities.append(d)
    d.model = DECAL
    for ent in (g, d):   # both at the origin: exactly coplanar, zero lift
        ent.world_x = ent.world_y = ent.world_z = 0.0
    d.world_y = lift
    if bias:
        d.depth_bias = bias
    return shot()


def green(c):
    return c[1] > 150 and c[0] < 100


def lost(elev, azim, bias, **kw):
    """(footprint size, footprint pixels that are not decal green with the ground drawn)."""
    alone = render(elev, azim, bias, with_ground=False, **kw)
    foot = [(x, y) for y in range(H) for x in range(W) if green(px(alone, x, y))]
    both = render(elev, azim, bias, **kw)
    return len(foot), sum(1 for (x, y) in foot if not green(px(both, x, y)))


SWEEP = [(elev, azim) for elev in (8, 15, 25, 40, 60, 80) for azim in (0, 35, 70)]

# 1. The repro: without a bias the decal loses pixels to the coplanar ground.
total_lost = 0
for elev, azim in SWEEP:
    foot, miss = lost(elev, azim, 0.0)
    check(foot > 30, "elev=%d azim=%d: the decal has a footprint (%d px)" % (elev, azim, foot))
    total_lost += miss
    print("  bias 0   elev=%2d azim=%2d: %4d of %4d decal pixels lost" % (elev, azim, miss, foot))
check(total_lost > 0, "bias 0: the decal z-fights the ground (%d pixels lost over the sweep)" % total_lost)

# 1b. Why a lift is not the fix: lifted 0.01, the decal is clean without snap but still loses
#     pixels with it (snap tilts each triangle's depth plane by up to half a texel's slope).
lift_snap = sum(lost(el, az, 0.0, lift=0.01)[1] for el, az in SWEEP)
lift_nosnap = sum(lost(el, az, 0.0, lift=0.01, snap=False)[1] for el, az in SWEEP)
check(lift_nosnap == 0, "lift 0.01, snap off: the decal wins everywhere (%d lost)" % lift_nosnap)
check(lift_snap > 0, "lift 0.01, snap on: the decal still loses %d pixels" % lift_snap)

# 2. The property.
e = mcrfpy.Entity3D()
check(e.depth_bias == 0.0 and isinstance(e.depth_bias, float), "default depth_bias is 0.0")
e.depth_bias = -2.5
check(e.depth_bias == -2.5, "depth_bias round-trips")
e.depth_bias = 3
check(e.depth_bias == 3.0, "an int is accepted")
check(mcrfpy.Entity3D(depth_bias=-1.0).depth_bias == -1.0, "depth_bias= constructor kwarg")
for bad in (float("nan"), float("inf"), float("-inf")):
    try:
        e.depth_bias = bad
        check(False, "depth_bias = %r raises ValueError" % bad)
    except ValueError:
        pass
    try:
        mcrfpy.Entity3D(depth_bias=bad)
        check(False, "Entity3D(depth_bias=%r) raises ValueError" % bad)
    except ValueError:
        pass
check(e.depth_bias == 3.0, "a rejected value leaves depth_bias unchanged")
for bad in ("-1", None, [1.0]):
    try:
        e.depth_bias = bad
        check(False, "depth_bias = %r raises TypeError" % (bad,))
    except TypeError:
        pass
try:
    mcrfpy.Entity3D(depth_bias="-1")
    check(False, "Entity3D(depth_bias='-1') raises TypeError")
except TypeError:
    pass
try:
    del e.depth_bias
    check(False, "del depth_bias raises")
except (TypeError, AttributeError):
    pass
print("  ok: non-finite values raise ValueError, non-numbers TypeError")

# region: layers
# An eye on a flat face: the iris lies on the face, the pupil on the iris. Each stacked
# layer is pulled one more step toward the camera. Children do not inherit depth_bias.
face = mcrfpy.Entity3D()
iris = mcrfpy.Entity3D(depth_bias=-1.0)
pupil = mcrfpy.Entity3D(depth_bias=-2.0)
face.children.append(iris)
face.children.append(pupil)
# endregion
check((face.depth_bias, iris.depth_bias, pupil.depth_bias) == (0.0, -1.0, -2.0),
      "the guide's layered example keeps each entity's own bias")

child = mcrfpy.Entity3D()
parent = mcrfpy.Entity3D(depth_bias=-1.0)
parent.children.append(child)
check(child.depth_bias == 0.0, "a child does not inherit its parent's depth_bias")

a = mcrfpy.Entity3D()
a.animate("depth_bias", -2.0, 1.0, "linear")
for _ in range(3):
    mcrfpy.step(0.5)
check(a.depth_bias == -2.0, "depth_bias animates (%r)" % a.depth_bias)

# 3. With depth_bias=-1 the decal wins every pixel of its footprint, at every angle.
for elev, azim in SWEEP:
    foot, miss = lost(elev, azim, -1.0)
    check(miss == 0, "bias -1 elev=%d azim=%d: all %d decal pixels win (%d lost)" % (elev, azim, foot, miss))

print("PASS")
sys.exit(0)
