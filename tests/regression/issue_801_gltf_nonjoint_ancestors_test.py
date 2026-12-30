"""#801: a glTF skin with non-joint nodes above and between its joints.

A joint's global transform includes every ancestor node, joint or not (Blender's "Armature"
node is the usual one). The loader composed joint to joint only, so such a node's transform,
and any clip channel animating it, was lost, and one between two joints cut the skeleton in two.

Every file is compared with two equivalents that have no non-joint node, by pixels:
  "all-joints"  the same nodes, with the non-joint ones listed as joints too (exact by
                construction, whatever is posed or animated, sheared chains included);
  "baked"       the non-joint nodes' transforms multiplied into the joint below them.
The skeleton Python sees is the skin's joints only: no bone for a non-joint node.
"""
import json
import math
import os
import sys
import tempfile

import mcrfpy

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "unit"))
from _vp3d_pixels import make_viewport, shot  # noqa: E402
from _skin_gltf import write_skinned_gltf, trs_matrix  # noqa: E402

fails = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        fails.append(msg)


def zrot(deg):
    h = math.radians(deg) / 2
    return (0.0, 0.0, math.sin(h), math.cos(h))


IDENT = (0.0, 0.0, 0.0, 1.0)
ONE = (1, 1, 1)
_tmpdir = tempfile.TemporaryDirectory(prefix="mcrf801_")  # removed at exit
_n = [0]


def load(bones, boxes, clips=None, edit=None, **kw):
    _n[0] += 1
    path = write_skinned_gltf(os.path.join(_tmpdir.name, "m%d.gltf" % _n[0]), bones, boxes,
                              clips, **kw)
    if edit:
        with open(path) as f:
            g = json.load(f)
        edit(g)
        with open(path, "w") as f:
            json.dump(g, f)
    return mcrfpy.Model3D(path)


def draw(model, setup=None):
    _n[0] += 1
    vp = make_viewport("s801_%d" % _n[0], (0.0, 0.5, -8.0), (0.0, 0.5, 0.0))
    vp.add_layer("empty")
    e = mcrfpy.Entity3D(model=model)
    vp.entities.append(e)
    e.world_x, e.world_y, e.world_z = 0.0, 0.0, 0.0
    if setup:
        setup(e)
    return shot()[3], e


def at(clip, t):
    def setup(e):
        e.anim_clip = clip
        e.anim_paused = True
        e.anim_time = t
    return setup


def pose_b1(e):
    e.set_bone_pose("b1", rotation=zrot(-40), translation=(0.2, 0.9, 0.0))


def pose_over_clip(e):
    at("arm", 0.75)(e)
    pose_b1(e)


def compare(what, got, want, cases):
    """The same pixels in every case, and pixels that depend on the case."""
    if "all-joints" in what:
        rest = dict(zip(want.bone_names, want.bone_rest))
        check(all(rest[n] == r for n, r in zip(got.bone_names, got.bone_rest)),
              "%s: each joint has the same bone_rest" % what)
    seen = set()
    for case, setup in cases:
        w, ew = draw(want, setup)
        g, eg = draw(got, setup)
        check(sum(w) > 0, "%s: %s: the reference draws something" % (what, case))
        check(g == w, "%s: %s: the same pixels (%d of %d bytes differ)"
              % (what, case, sum(a != b for a, b in zip(g, w)), len(w)))
        for name in got.bone_names:
            check(eg.get_bone_pose(name) == ew.get_bone_pose(name),
                  "%s: %s: get_bone_pose(%r)" % (what, case, name))
        seen.add(w)
    check(len(seen) == len(cases), "%s: the %d cases draw differently" % (what, len(cases)))


# Bind space: three boxes up +Y, one per joint, and a branch.
def column(j0, j1, j2):
    return [((0, 0.5, 0), (0.2, 0.45, 0.2), j0),
            ((0.15, 1.5, 0), (0.25, 0.45, 0.2), j1),
            ((0, 2.5, 0), (0.15, 0.3, 0.2), j2)]


BIND = [trs_matrix((0, -y, 0), IDENT, ONE) for y in (0, 1, 2)]
NOBIND = trs_matrix((0, 0, 0), IDENT, ONE)

# --- 1. a rotated, scaled and moved non-joint node above the root joint --------------------------
print("-- above the root")
ARM = ((0.5, 1.5, 0.0), zrot(90), (0.5, 0.5, 0.5))
CHAIN = [("b0", 0, (0, 0.25, 0), IDENT, ONE),
         ("b1", 1, (0, 1, 0), zrot(25), ONE),
         ("b2", 2, (0, 1, 0), IDENT, ONE)]
above = [("Armature", -1) + ARM] + CHAIN
clips = {"wave": [(2, "rotation", [0.0, 1.0], [IDENT, zrot(70)])]}
# baked: the root is Armature * b0 = T(arm.t + R90 * 0.5 * (0, .25, 0)) R90 S.5
baked = [("b0", -1, (0.5 - 0.125, 1.5, 0.0), zrot(90), (0.5, 0.5, 0.5)),
         ("b1", 0) + CHAIN[1][2:], ("b2", 1) + CHAIN[2][2:]]
CASES = [("rest", None), ("a clip on a joint", at("wave", 0.5)), ("b1 posed", pose_b1)]
m = load(above, column(1, 2, 3), clips, ibm=[NOBIND] + BIND, non_joints=(0,))
check(m.bone_names == ("b0", "b1", "b2") and m.bone_count == 3 and m.bone_parents == (-1, 0, 1),
      "only the joints are bones: %r %r" % (m.bone_names, m.bone_parents))
check(m.bone_rest[0][0] == (0.0, 0.25, 0.0) and m.bone_rest[0][2] == (1.0, 1.0, 1.0),
      "bone_rest is the joint's own node transform: %r" % (m.bone_rest[0],))
compare("above, all-joints", m, load(above, column(1, 2, 3), clips, ibm=[NOBIND] + BIND), CASES)
compare("above, baked", m,
        load(baked, column(0, 1, 2), {"wave": [(1,) + clips["wave"][0][1:]]}, ibm=BIND), CASES)
m2 = load(above, column(1, 2, 3), clips, ibm=[NOBIND] + BIND, non_joints=(0,), matrix_nodes=True)
check(draw(m2)[0] == draw(m)[0], "a non-joint node given as a matrix draws the same")

# --- 2. the usual export: inverse bind matrices made with the Armature in the chain ---------------
# The rest is then the bind, so the model draws its vertices where they were given.
print("-- bind matrices that include the Armature")
straight = [("Armature", -1, (0, 0, 0), zrot(90), (2, 2, 2)),
            ("b0", 0, (0, 0, 0), IDENT, ONE),
            ("b1", 1, (0, 0.5, 0), IDENT, ONE),
            ("b2", 2, (0, 0.5, 0), IDENT, ONE)]
# inverse of Armature * T(0, y, 0): T(0, -y, 0) S(1/2) R(-90)
inv = [trs_matrix((0, -y, 0), zrot(-90), (0.5, 0.5, 0.5)) for y in (0, 0.5, 1.0)]
plain = [("b0", -1, (0, 0, 0), IDENT, ONE), ("b1", 0, (0, 1, 0), IDENT, ONE),
         ("b2", 1, (0, 1, 0), IDENT, ONE)]
ref = load(plain, column(0, 1, 2), ibm=BIND)
want, _ = draw(ref)
for tag, ibm in (("the file's", [NOBIND] + inv), ("computed", None)):
    m = load(straight, column(1, 2, 3), ibm=ibm, non_joints=(0,))
    check(draw(m)[0] == want, "%s inverse binds: the vertices draw where they were given" % tag)
    check(m.bounds == ref.bounds, "%s inverse binds: the bounds are the vertices'" % tag)

# --- 3. a non-joint node between two joints --------------------------------------------------------
print("-- between two joints")
GAP = ((0.25, 0.5, 0.0), zrot(90), (0.5, 0.5, 0.5))
gapped = [("b0", -1, (0, 0, 0), IDENT, ONE),
          ("gap", 0) + GAP,
          ("b1", 1, (0, 0.5, 0), IDENT, ONE),
          ("b2", 2, (0, 1, 0), zrot(-30), ONE)]
gclips = {"root": [(0, "rotation", [0.0, 1.0], [IDENT, zrot(-80)])],
          "arm": [(1, "translation", [0.0, 1.0], [GAP[0], (0.25, 1.5, 0.0)])]}
gibm = [BIND[0], NOBIND, BIND[1], BIND[2]]
# b1 baked: gap * b1 = T(gap.t + R90 * .5 * (0, .5, 0)) R90 S.5
gbaked = [("b0", -1, (0, 0, 0), IDENT, ONE),
          ("b1", 0, (0.25 - 0.25, 0.5, 0.0), GAP[1], GAP[2]),
          ("b2", 1) + gapped[3][2:]]


def move_root(e):
    e.set_bone_pose("b0", rotation=zrot(35))


GCASES = [("rest", None), ("the parent's clip", at("root", 0.5)), ("the parent posed", move_root)]
m = load(gapped, column(0, 2, 3), gclips, ibm=gibm, non_joints=(1,))
check(m.bone_names == ("b0", "b1", "b2") and m.bone_parents == (-1, 0, 1),
      "the parent is linked across the gap: %r %r" % (m.bone_names, m.bone_parents))
compare("between, all-joints", m, load(gapped, column(0, 2, 3), gclips, ibm=gibm),
        GCASES + [("b1 posed", pose_b1), ("the gap node's clip", at("arm", 0.5)),
                  ("b1 posed over the gap's clip", pose_over_clip)])
compare("between, baked", m,
        load(gbaked, column(0, 1, 2), {"root": gclips["root"]}, ibm=BIND), GCASES)
back = load(gapped, column(0, 2, 3), gclips, ibm=gibm, non_joints=(1,), joint_order=[3, 2, 0])
check(back.bone_names == ("b0", "b1", "b2") and back.bone_parents == (-1, 0, 1),
      "child-first joints are ordered parent-first across the gap: %r" % (back.bone_names,))
compare("between, child-first joints", back, m, GCASES)

# --- 4. an animated Armature, shared by two root joints, below another plain node -------------------
print("-- animated")
two = [("World", -1, (0, 0.5, 0), zrot(10), (1.0, 0.5, 1.0)),
       ("Armature", 0, (0, 0, 0), zrot(-20), ONE),
       ("b0", 1, (-0.5, 0, 0), IDENT, ONE),
       ("b1", 1, (0.5, 1, 0), zrot(15), ONE)]
boxes = [((0, 0.5, 0), (0.2, 0.45, 0.2), 2), ((0, 1.5, 0), (0.3, 0.45, 0.2), 3)]
aclips = {"arm": [(1, "rotation", [0.0, 1.0], [zrot(-20), zrot(100)]),
                  (1, "scale", [0.0, 1.5], [ONE, (0.5, 2.0, 1.0)]),
                  (0, "translation", [0.0, 1.5], [(0, 0.5, 0), (0.75, -0.5, 0)])],
          "both": [(1, "translation", [0.0, 1.0], [(0, 0, 0), (1, 0, 0)]),
                   (2, "rotation", [0.0, 1.0], [IDENT, zrot(90)])]}
aibm = [NOBIND, NOBIND, BIND[0], BIND[1]]
m = load(two, boxes, aclips, ibm=aibm, non_joints=(0, 1))
check(sorted(m.animation_clips) == ["arm", "both"],
      "a clip animating non-joint nodes only is a clip: %r" % (m.animation_clips,))
check(m.bone_names == ("b0", "b1") and m.bone_parents == (-1, -1), "two root bones, no others")
compare("animated, all-joints", m, load(two, boxes, aclips, ibm=aibm),
        [("rest", None), ("t=0.5", at("arm", 0.5)), ("t=1.25", at("arm", 1.25)),
         ("with a joint's channel", at("both", 0.5)), ("b1 posed over it", pose_over_clip)])
_, e = draw(m, at("arm", 1.25))
pose = e.get_bone_pose("b0")
check(all(c is None for c in pose), "the Armature's clip sets no pose on b0: %r" % (pose,))

# A clip that plays reaches the end of the non-joint channels (1.5 s), not the joints'.
vp = make_viewport("s801_play", (0.0, 0.5, -8.0), (0.0, 0.5, 0.0))
e = mcrfpy.Entity3D(model=m)
vp.entities.append(e)
done = []
e.on_anim_complete = lambda ent, clip: done.append(clip)
e.anim_loop = False
e.anim_clip = "arm"
for _ in range(14):
    mcrfpy.step(0.1)
check(done == [], "the clip still plays at 1.4 s")
for _ in range(2):
    mcrfpy.step(0.1)
check(done == ["arm"], "the clip ends after 1.5 s: %r" % (done,))

# --- 5. the skinned mesh node's own transform is ignored; as an ancestor of a joint it counts -------
print("-- the mesh node")
want, _ = draw(load(above, column(1, 2, 3), ibm=[NOBIND] + BIND, non_joints=(0,)))
moved = {"ibm": [NOBIND] + BIND, "non_joints": (0,), "mesh_trs": ((1, 1, 0), zrot(45), (2, 2, 2))}
check(draw(load(above, column(1, 2, 3), **moved))[0] == want, "its own transform is ignored")


def skeleton_under_mesh(g):
    g["nodes"][0]["children"] = [1]
    g["scenes"][0]["nodes"].remove(1)


under = load(above, column(1, 2, 3), edit=skeleton_under_mesh, **moved)
as_node = [("mesh above", -1) + moved["mesh_trs"]] + [(b[0], b[1] + 1) + b[2:] for b in above]
check(draw(under)[0] == draw(load(as_node, column(2, 3, 4), ibm=[NOBIND] * 2 + BIND,
                                  non_joints=(0, 1)))[0],
      "a mesh node above the joints moves them, as any ancestor")


# --- 6. a cycle through a non-joint node is still refused --------------------------------------------
def cycle(g):
    g["nodes"][4]["children"] = [1]
    g["scenes"][0]["nodes"].remove(1)


try:
    load(above, column(1, 2, 3), edit=cycle, non_joints=(0,))
    check(False, "a cycle through the Armature loads")
except ValueError as exc:
    check("cycle" in str(exc), "a cycle through the Armature is a ValueError: %s" % exc)

if fails:
    print("FAIL: %d check(s)" % len(fails))
    sys.exit(1)
print("PASS")
sys.exit(0)
