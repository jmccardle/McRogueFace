"""#838: a glTF clip is sampled with its samplers' interpolation: LINEAR, STEP or CUBICSPLINE.

The loader read every channel as LINEAR: a STEP clip blended between its keys, and a CUBICSPLINE
clip, which stores (in-tangent, value, out-tangent) per key, played its tangents as poses.

What a clip gives a bone is read as the start value of an animation on that bone (#791: it
starts from what the clip shows), and compared with the formulas of the glTF 2.0 specification
(appendix C) written out here. Non-joint nodes (#801), which have no bone to read, are compared
by pixels with the same file whose nodes are all joints.
"""
import json
import math
import os
import sys
import tempfile

import mcrfpy

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "unit"))
from _vp3d_pixels import make_viewport, shot  # noqa: E402
from _skin_gltf import write_skinned_gltf  # noqa: E402

fails = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        fails.append(msg)


def zrot(deg):
    h = math.radians(deg) / 2
    return (0.0, 0.0, math.sin(h), math.cos(h))


IDENT = (0.0, 0.0, 0.0, 1.0)
ONE = (1.0, 1.0, 1.0)
CHAIN = [("b0", -1, (0, 0, 0), IDENT, ONE), ("b1", 0, (0, 1, 0), IDENT, ONE)]
BOXES = [((0, 0.5, 0), (0.2, 0.45, 0.2), 0), ((0.1, 1.5, 0), (0.3, 0.45, 0.2), 1)]
_tmpdir = tempfile.TemporaryDirectory(prefix="mcrf838_")
_n = [0]


def load(clips, bones=CHAIN, boxes=BOXES, **kw):
    _n[0] += 1
    return mcrfpy.Model3D(write_skinned_gltf(
        os.path.join(_tmpdir.name, "m%d.gltf" % _n[0]), bones, boxes, clips, **kw))


def entity(model, clip, t=None):
    e = mcrfpy.Entity3D(model=model)
    e.anim_clip = clip
    if t is not None:
        e.anim_paused = True
        e.anim_time = t
    return e


def shown(e, path, bone="b1"):
    """The value the clip gives `bone`'s component now."""
    a = e.animate("bone[%s].%s" % (bone, path), IDENT if path == "rotation" else ONE, 1.0)
    value = tuple(a.get_current_value())
    a.stop()
    e.clear_bone_pose(bone)
    return value


def close(a, b, eps=2e-6):
    return len(a) == len(b) and all(abs(x - y) <= eps for x, y in zip(a, b))


# --- the specification's formulas ----------------------------------------------------------------
def unit(q):
    n = math.sqrt(sum(c * c for c in q))
    return tuple(c / n for c in q)


def reference(path, times, values, mode, t):
    rot = path == "rotation"
    value = (lambda k: values[3 * k + 1]) if mode == "CUBICSPLINE" else (lambda k: values[k])
    if t <= times[0]:
        return value(0)
    if t >= times[-1]:
        return value(len(times) - 1)
    k = max(i for i, key in enumerate(times) if key <= t)
    td = times[k + 1] - times[k]
    s = (t - times[k]) / td
    a, b = value(k), value(k + 1)
    if mode == "STEP":
        return a
    if mode == "LINEAR":
        if not rot:
            return tuple(x + (y - x) * s for x, y in zip(a, b))
        dot = sum(x * y for x, y in zip(a, b))
        ang = math.acos(min(1.0, abs(dot)))
        if ang < 1e-6:
            return a
        sign = 1 if dot >= 0 else -1
        return tuple((math.sin(ang * (1 - s)) * x + sign * math.sin(ang * s) * y) / math.sin(ang)
                     for x, y in zip(a, b))
    out_tan, in_tan = values[3 * k + 2], values[3 * (k + 1)]
    p = tuple((2 * s**3 - 3 * s**2 + 1) * v0 + td * (s**3 - 2 * s**2 + s) * m0
              + (-2 * s**3 + 3 * s**2) * v1 + td * (s**3 - s**2) * m1
              for v0, m0, v1, m1 in zip(a, out_tan, b, in_tan))
    return unit(p) if rot else p


# --- 1. every mode on every path, before, at, between and past the keys ---------------------------
# Intervals that differ (0.25, 0.5, 1), so a tangent not scaled by its own interval shows.
TIMES = [0.25, 0.5, 1.0, 2.0]
V3 = [(0.0, 1.0, 0.0), (1.0, 1.5, -0.5), (-0.5, 2.0, 0.25), (0.25, 1.0, 0.5)]
S3 = [(1.0, 1.0, 1.0), (0.5, 2.0, 1.5), (2.0, 0.5, 1.0), (1.25, 1.0, 0.75)]
QUATS = [zrot(0), zrot(80), unit((0.4, 0.1, 0.3, 0.8)), zrot(-60)]
TAN3 = [((9.0, 9.0, 9.0), (2.0, -1.0, 0.5)), ((-1.0, 3.0, 0.25), (4.0, 0.0, -2.0)),
        ((0.5, -2.0, 1.0), (-3.0, 1.0, 1.5)), ((2.0, 1.0, -1.0), (9.0, 9.0, 9.0))]
TAN4 = [((9.0, 9.0, 9.0, 9.0), (0.5, 0.0, 1.0, -0.5)), ((0.25, -0.5, 1.0, 0.0), (1.0, 0.5, -1.0, 0.5)),
        ((-0.5, 0.25, 0.0, 1.0), (0.0, 1.0, 0.5, 0.25)), ((1.0, 0.0, -1.0, 0.5), (9.0, 9.0, 9.0, 9.0))]


def spline(values, tangents):
    return [x for v, (i, o) in zip(values, tangents) for x in (i, v, o)]


DATA = {"translation": (V3, TAN3), "rotation": (QUATS, TAN4), "scale": (S3, TAN3)}
AT = [0.0, 0.125, 0.25, 0.3125, 0.375, 0.5, 0.625, 0.75, 0.9375, 1.0, 1.25, 1.5, 1.96875, 2.0, 3.0]
MODES = ("LINEAR", "STEP", "CUBICSPLINE", None)
channels = {}
for path, (values, tangents) in DATA.items():
    for mode in MODES:
        channels["%s %s" % (path, mode)] = (
            1, path, TIMES, spline(values, tangents) if mode == "CUBICSPLINE" else values, mode)
model = load({name: [ch] for name, ch in channels.items()})
for name, (_, path, times, values, mode) in channels.items():
    bad = []
    for t in AT:
        got = shown(entity(model, name, t), path)
        want = reference(path, times, values, mode or "LINEAR", t)
        if not close(got, want):
            bad.append((t, got, want))
    check(not bad, "%s: the specification's value at every time%s"
          % (name, "" if not bad else ": %d wrong, first t=%r got %r want %r" % ((len(bad),) + bad[0])))

# The three channels of one clip each keep their own mode.
mixed = load({"mixed": [channels["translation STEP"], channels["rotation CUBICSPLINE"],
                        channels["scale LINEAR"]]})
for name in ("translation STEP", "rotation CUBICSPLINE", "scale LINEAR"):
    _, path, times, values, mode = channels[name]
    check(close(shown(entity(mixed, "mixed", 0.75), path), reference(path, times, values, mode, 0.75)),
          "one clip, a mode per channel: %s" % name)

# --- 2. the shortest-path flip is LINEAR's only ---------------------------------------------------
# q and -q are one rotation. LINEAR goes from +10 to -(+30) the short way; a spline goes through
# the values as they are written, the long way round.
print("-- opposite signs")
far = tuple(-c for c in zrot(30))
zero = (0.0, 0.0, 0.0, 0.0)
model = load({"line": [(1, "rotation", [0.0, 1.0], [zrot(10), far], "LINEAR")],
              "curve": [(1, "rotation", [0.0, 1.0], [zero, zrot(10), zero, zero, far, zero],
                         "CUBICSPLINE")]})
check(close(shown(entity(model, "line", 0.5), "rotation"), zrot(20)), "LINEAR takes the short way")
want = unit(tuple(a + b for a, b in zip(zrot(10), far)))
got = shown(entity(model, "curve", 0.5), "rotation")
check(close(got, want, 1e-5), "CUBICSPLINE does not flip: %r, want %r" % (got, want))

# --- 3. one key: that value at every time ---------------------------------------------------------
print("-- one key")
T1 = (0.5, 1.25, 0.0)
one = {}
for mode in ("LINEAR", "STEP", "CUBICSPLINE"):
    values = [(7.0, 7.0, 7.0), T1, (8.0, 8.0, 8.0)] if mode == "CUBICSPLINE" else [T1]
    one[mode + " at 0"] = [(1, "translation", [0.0], values, mode)]
    one[mode + " at 1"] = [(1, "translation", [1.0], values, mode)]
model = load(one)
for name in one:
    got = [shown(entity(model, name, t), "translation") for t in (0.0, 0.5, 1.0, 2.0)]
    check(got == [T1] * 4, "%s: %r" % (name, got))
    e = entity(model, name)           # playing, looping (the default)
    vp = make_viewport("one_" + name, (0.0, 1.0, -6.0), (0.0, 1.0, 0.0))
    vp.entities.append(e)
    for _ in range(3):
        mcrfpy.step(0.25)
    duration = 1.0 if name.endswith("1") else 0.0
    check(e.anim_time == (0.75 if duration else 0.0) and shown(e, "translation") == T1,
          "%s: plays at anim_time %r" % (name, e.anim_time))

# --- 4. playing: the pose changes on the frame that reaches a key; the wrap shows the first key ----
print("-- playing")
P = [(0.0, 1.0, 0.0), (1.0, 1.0, 0.0), (2.0, 1.0, 0.0)]
model = load({"walk": [(1, "translation", [0.0, 0.5, 1.0], P, "STEP")],
              "late": [(1, "translation", [0.25, 0.5, 1.0], P, "STEP")]})


def play(clip, frames, **attrs):
    vp = make_viewport("play_%s_%d" % (clip, len(attrs)), (0.0, 1.0, -6.0), (0.0, 1.0, 0.0))
    e = entity(model, clip)
    for k, v in attrs.items():
        setattr(e, k, v)
    vp.entities.append(e)
    out = []
    for _ in range(frames):
        mcrfpy.step(0.125)
        out.append(shown(e, "translation")[0])
    return e, out


# frames end at 1/8, 2/8, ...; the last key is reached exactly as the clip wraps to 0
check(play("walk", 17)[1] == [0, 0, 0, 1, 1, 1, 1, 0] * 2 + [0], "looping: %r" % play("walk", 17)[1])
check(play("late", 9)[1] == [0, 0, 0, 1, 1, 1, 1, 0, 0],
      "a first key after 0 is held from 0, wrap included")
ended = []
e, got = play("walk", 10, anim_loop=False, on_anim_complete=lambda ent, clip: ended.append(ent.anim_time))
check(got == [0, 0, 0, 1, 1, 1, 1, 2, 2, 2], "not looping: ends on the last key: %r" % got)
check(ended == [1.0] and e.anim_time == 1.0, "a clip lasts to its last key: %r" % ended)
nudge = 2.0 ** -24                    # the float just below 0.5
check(shown(entity(model, "walk", 0.5 - nudge * 2), "translation") == P[0]
      and shown(entity(model, "walk", 0.5), "translation") == P[1], "a key's value starts exactly on the key")
model = load({"swim": [(1, "translation", [0.0, 0.5, 2.0], spline(P, TAN3), "CUBICSPLINE")]})
e, _ = play("swim", 16, anim_loop=False)
check(e.anim_time == 2.0 and shown(e, "translation") == P[2],
      "a CUBICSPLINE clip lasts to its last key too, and ends on its value")

# Two keys at one time (how a LINEAR file writes a jump): never a division by zero.
twin = [0.0, 0.5, 0.5, 1.0]
P4 = [P[0], P[1], P[2], P[0]]
model = load({"step": [(1, "translation", twin, P4, "STEP")],
              "spline": [(1, "translation", twin, spline(P4, [((0,) * 3, (0,) * 3)] * 4), "CUBICSPLINE")]})
for clip in ("step", "spline"):
    check(shown(entity(model, clip, 0.5), "translation") == P[2], "%s: the later of two equal keys" % clip)

# --- 5. with bone poses and held animations (#791, #806) -------------------------------------------
print("-- layers")
clips = {"walk": [(1, "translation", [0.0, 0.5, 1.0], P, "STEP"),
                  (1, "rotation", [0.0, 0.5, 1.0], [zrot(0), zrot(40), zrot(80)], "STEP")]}
model = load(clips)


def frame(e):
    vp = make_viewport("layers_%d" % _n[0], (0.5, 1.0, -6.0), (0.5, 1.0, 0.0))
    _n[0] += 1
    vp.add_layer("empty")
    vp.entities.append(e)
    e.world_x = e.world_y = e.world_z = 0.0
    return shot()[3]


def posed(t=None, **pose):
    e = entity(model, "walk" if t is not None else "", t)
    if pose:
        e.set_bone_pose("b1", **pose)
    return frame(e)


check(posed(0.25) == posed(0.0) != posed(0.5), "between the keys the drawing is the first key's")
check(posed(0.75) == posed(translation=P[1], rotation=zrot(40)), "and it is the key's pose")
check(posed(0.75, rotation=zrot(-30)) == posed(translation=P[1], rotation=zrot(-30)),
      "a pose replaces one component, the stepped clip keeps the other")
# hold= on one component samples on its own grid while the clip steps the other
e = entity(model, "walk")
vp = make_viewport("held", (0.5, 1.0, -6.0), (0.5, 1.0, 0.0))
vp.entities.append(e)
mcrfpy.step(0.125)
while e.anim_time != 0.5:             # start on the key at 0.5
    mcrfpy.step(0.125)
a = e.animate("bone[b1].translation", (3.0, 1.0, 0.0), 1.0, hold=0.25)
check(tuple(a.get_current_value()) == P[1], "a held animation starts from the stepped value")
xs = []
for _ in range(4):
    mcrfpy.step(0.125)
    xs.append(e.get_bone_pose("b1")[1][0])
check(all(any(abs(x - w) < 1e-6 for w in (1.0, 1.25, 1.5, 1.75, 2.0)) for x in xs) and xs[-1] > 1.0
      and len(set(xs)) < len(xs), "and holds its own poses over the clip: %r" % xs)
check(close(e.get_bone_pose("b1")[1], (xs[-1], 1.0, 0.0)) and e.get_bone_pose("b1")[0] is None,
      "the clip still drives the rotation")

# --- 6. non-joint nodes (#801) --------------------------------------------------------------------
print("-- non-joint nodes")
ARM = [("Armature", -1, (0, 0, 0), IDENT, ONE), ("b0", 0, (0, 0, 0), IDENT, ONE),
       ("b1", 1, (0, 1, 0), IDENT, ONE)]
ABOXES = [(c, h, j + 1) for c, h, j in BOXES]
TK = [0.0, 1.0]
AV = {"translation": [(0, 0, 0), (1, 0.5, 0)], "rotation": [zrot(0), zrot(70)],
      "scale": [ONE, (0.5, 1.5, 1.0)]}
AT0 = {"translation": ((0,) * 3, (2.0, 1.0, 0.0)), "rotation": ((0,) * 4, (0.0, 0.0, 1.5, 0.0)),
       "scale": ((0,) * 3, (1.0, -1.0, 0.0))}
clips = {}
for path, values in AV.items():
    clips[path + " LINEAR"] = [(0, path, TK, values, "LINEAR")]
    clips[path + " STEP"] = [(0, path, TK, values, "STEP")]
    clips[path + " CUBICSPLINE"] = [(0, path, TK, spline(values, [AT0[path]] * 2), "CUBICSPLINE")]
node = load(clips, ARM, ABOXES, non_joints=(0,))
joint = load(clips, ARM, ABOXES)
for path in AV:
    pics = {}
    for mode in ("LINEAR", "STEP", "CUBICSPLINE"):
        name = "%s %s" % (path, mode)
        pics[mode] = [frame(entity(node, name, t)) for t in (0.0, 0.25, 1.0)]
        check(pics[mode] == [frame(entity(joint, name, t)) for t in (0.0, 0.25, 1.0)],
              "%s on a non-joint node draws as on a joint" % name)
    check(pics["STEP"][1] == pics["STEP"][0] != pics["STEP"][2], "%s STEP holds the first key" % path)
    check(len({pics[m][1] for m in pics}) == 3, "%s: the three modes differ between the keys" % path)
    check(len({tuple(pics[m][i] for i in (0, 2)) for m in pics}) == 1, "%s: and agree on them" % path)

# --- 7. a sampler whose keys and values disagree does not load ------------------------------------
print("-- malformed")
V = [(0.0, 1.0, 0.0)] * 9
Q = [IDENT] * 9
NAN, INF = float("nan"), float("inf")
BAD = {
    "LINEAR, a value short": (1, "translation", TK, V[:1], "LINEAR"),
    "LINEAR, a value over": (1, "rotation", TK, Q[:3], "LINEAR"),
    "LINEAR, values as for a spline": (1, "translation", TK, V[:6], "LINEAR"),
    "STEP, a value short": (1, "scale", [0.0, 0.5, 1.0], V[:2], "STEP"),
    "CUBICSPLINE without tangents": (1, "translation", TK, V[:2], "CUBICSPLINE"),
    "CUBICSPLINE, a value short": (1, "rotation", TK, Q[:5], "CUBICSPLINE"),
    "a non-joint node's channel": (0, "translation", TK, V[:3], "STEP"),
    "keys going back in time": (1, "translation", [0.0, 1.0, 0.5], V[:3], "STEP"),
    "a NaN key": (1, "translation", [0.0, NAN, 1.0], V[:3], "LINEAR"),
    "an infinite key": (1, "translation", [0.0, INF, 1.0], V[:3], "LINEAR"),
}
for what, channel in BAD.items():
    joint0 = channel[0] + 1 if channel[0] else 0
    try:
        load({"fine": [(2, "translation", TK, V[:2])], "broken clip": [(joint0,) + channel[1:]]},
             ARM, ABOXES, non_joints=(0,))
        check(False, "%s: loaded" % what)
    except ValueError as exc:
        check("'broken clip'" in str(exc) and channel[1] in str(exc), "%s: %s" % (what, exc))


def vec3_rotation(path):
    """A rotation channel whose output accessor holds VEC3s."""
    with open(path) as f:
        g = json.load(f)
    g["accessors"][g["animations"][0]["samplers"][0]["output"]]["type"] = "VEC3"
    with open(path, "w") as f:
        json.dump(g, f)
    return path


try:
    mcrfpy.Model3D(vec3_rotation(write_skinned_gltf(
        os.path.join(_tmpdir.name, "vec3.gltf"), CHAIN, BOXES,
        {"broken clip": [(1, "rotation", TK, Q[:2])]})))
    check(False, "a rotation of VEC3s: loaded")
except ValueError as exc:
    check("'broken clip'" in str(exc) and "VEC4" in str(exc), "a rotation of VEC3s: %s" % exc)

if fails:
    print("FAIL: %d check(s)" % len(fails))
    sys.exit(1)
print("PASS")
sys.exit(0)
