"""#798: a glTF skin whose `joints` list a child before its parent.

Skeleton::computeGlobalTransforms composes the bones in index order, so it needs every
parent before its children; glTF does not promise that order. The loader puts the bones in
parent-first order (a stable reorder: a file already parent-first keeps its order) and
remaps the vertex joints, inverse bind matrices and clip channels with them.

The same skeleton is written three times: joints in bone order, and in two child-first
orders. Each must draw the same pixels (rest, posed by name, a clip, a bent rest whose
inverse bind matrices the loader computes), and give each bone the same parent and rest by
name. A node cycle through the joints is a ValueError at load.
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
_tmpdir = tempfile.TemporaryDirectory(prefix="mcrf798_")  # removed at exit
tmp = _tmpdir.name

# b0 root; b1, b2 a chain up from it; b3 a side branch off b0. The rest bends b1 so the rest
# is not the bind (the bind matrices below are the straight chain).
BONES = [("b0", -1, (0, 0, 0), IDENT, (1, 1, 1)),
         ("b1", 0, (0, 1, 0), zrot(25), (1, 1, 1)),
         ("b2", 1, (0, 1, 0), IDENT, (1, 1, 1)),
         ("b3", 0, (0.6, 0.4, 0), zrot(-60), (1, 1, 1))]
BOXES = [((0, 0.5, 0), (0.15, 0.45, 0.15), 0),
         ((0, 1.5, 0), (0.15, 0.45, 0.15), 1),
         ((0, 2.5, 0), (0.15, 0.45, 0.15), 2),
         ((0.6, 0.9, 0), (0.1, 0.4, 0.1), 3)]
IBM = [trs_matrix((0, 0, 0), IDENT, (1, 1, 1)),
       trs_matrix((0, -1, 0), IDENT, (1, 1, 1)),
       trs_matrix((0, -2, 0), IDENT, (1, 1, 1)),
       trs_matrix((-0.6, -0.4, 0), IDENT, (1, 1, 1))]
CLIPS = {"wave": [(1, "rotation", [0.0, 1.0], [IDENT, zrot(70)]),
                  (3, "translation", [0.0, 1.0], [(0.6, 0.4, 0), (0.9, 0.2, 0)])]}
ORDERS = {"parent-first": [0, 1, 2, 3], "child-first": [2, 3, 1, 0], "reversed": [3, 2, 1, 0]}


def load(order, ibm, tag):
    path = os.path.join(tmp, "%s_%s.gltf" % (tag, order))
    return mcrfpy.Model3D(write_skinned_gltf(path, BONES, BOXES, CLIPS, ibm=ibm,
                                             joint_order=ORDERS[order]))


_n = [0]


def draw(model, setup=None):
    _n[0] += 1
    vp = make_viewport("o798_%d" % _n[0], (0.0, 1.5, -7.0), (0.0, 1.5, 0.0))
    vp.add_layer("empty")
    e = mcrfpy.Entity3D(model=model)
    vp.entities.append(e)
    e.world_x, e.world_y, e.world_z = 0.0, 0.0, 0.0
    if setup:
        setup(e)
    img = shot()
    return img[3], e


def by_name(model):
    names = model.bone_names
    return {n: (names[p] if p >= 0 else None, model.bone_rest[i])
            for i, (n, p) in enumerate(zip(names, model.bone_parents))}


def pose_b1(e):
    e.set_bone_pose("b1", rotation=zrot(-40))
    e.set_bone_pose("b0", translation=(0.3, 0.0, 0.0))


def clip_at_half(e):
    e.anim_clip = "wave"
    e.anim_paused = True
    e.anim_time = 0.5


CASES = [("rest", None), ("posed by name", pose_b1), ("clip", clip_at_half)]

for ibm, tag in ((IBM, "ibm"), (None, "computed-ibm")):
    print("-- inverse bind matrices: %s" % tag)
    models = {o: load(o, ibm, tag) for o in ORDERS}
    ref = models["parent-first"]
    check(ref.bone_names == ("b0", "b1", "b2", "b3"), "a parent-first file keeps its order")
    for o, m in models.items():
        parents = m.bone_parents
        check(all(p < i for i, p in enumerate(parents)),
              "%s: every parent is an earlier bone %r" % (o, parents))
        check(by_name(m) == by_name(ref), "%s: each bone's parent and rest, by name" % o)
        check(m.bone_index("b2") == m.bone_names.index("b2"), "%s: bone_index follows bone_names" % o)
    for case, setup in CASES:
        want, _ = draw(ref, setup)
        check(sum(want) > 0, "%s: the parent-first model draws something" % case)
        for o in ("child-first", "reversed"):
            got, e = draw(models[o], setup)
            check(got == want, "%s: %s draws the parent-first pixels" % (case, o))
            if setup is pose_b1:
                check(e.get_bone_pose("b1")[0] is not None and e.get_bone_pose("b0")[1] is not None,
                      "%s: the pose is held by name" % o)

# The reordering is visible: a child-first file's bones are numbered parent-first.
rev = load("reversed", IBM, "names")
check(rev.bone_names == ("b0", "b3", "b1", "b2"),
      "reversed joints [b3, b2, b1, b0] become [b0, b3, b1, b2] (%r)" % (rev.bone_names,))

# --- a node cycle through the joints is refused ------------------------------------------------
cyc = write_skinned_gltf(os.path.join(tmp, "cycle.gltf"), BONES, BOXES)
with open(cyc) as f:
    g = json.load(f)
g["nodes"][3]["children"] = [1]                    # b2 -> b0: b0 -> b1 -> b2 -> b0
g["scenes"][0]["nodes"] = [n for n in g["scenes"][0]["nodes"] if n != 1]
with open(cyc, "w") as f:
    json.dump(g, f)
try:
    mcrfpy.Model3D(cyc)
    check(False, "a joint cycle loads")
except ValueError as exc:
    check("cycle" in str(exc), "a joint cycle is a ValueError: %s" % exc)

if fails:
    print("FAIL: %d check(s)" % len(fails))
    sys.exit(1)
print("PASS")
sys.exit(0)
