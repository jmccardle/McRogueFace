"""#791 part 2: Model3D.bone_index(), bone_names, bone_parents, bone_rest."""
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


def raises(exc, fn, *a):
    try:
        fn(*a)
    except exc as e:
        return str(e)
    except Exception as e:  # noqa: BLE001
        return None
    return None


def close(a, b, eps=1e-5):
    return all(abs(x - y) < eps for x, y in zip(a, b))


sprout = mcrfpy.Model3D("../assets/models/sprout.glb")
check(sprout.bone_names == ("root", "mid", "tip"), "sprout bone_names %r" % (sprout.bone_names,))
check(sprout.bone_parents == (-1, 0, 1), "sprout bone_parents %r" % (sprout.bone_parents,))
check([sprout.bone_index(n) for n in ("root", "mid", "tip")] == [0, 1, 2], "bone_index by name")
rest = sprout.bone_rest
check(len(rest) == 3 and close(rest[1][0], (0, 0.5, 0)) and close(rest[1][1], (0, 0, 0, 1))
      and close(rest[1][2], (1, 1, 1)), "sprout mid rest TRS %r" % (rest[1],))

msg = raises(ValueError, sprout.bone_index, "nope")
check(msg is not None and "nope" in msg, "unknown bone name: ValueError (%s)" % msg)
check(raises(TypeError, sprout.bone_index, 1) is not None, "bone_index(int): TypeError")

h = math.sqrt(0.5)
tmp = tempfile.mkdtemp(prefix="mcrf791i_")
for matrix_nodes in (False, True):
    p = write_skinned_gltf(os.path.join(tmp, "m%d.gltf" % matrix_nodes),
                           [("a", -1, (1, 2, 3), (0, 0, h, h), (2, 1, 0.5)),
                            ("b", 0, (0, 1, 0), (h, 0, 0, h), (1, 1, 1))],
                           [((0, 0, 0), (0.1, 0.1, 0.1), 1)], matrix_nodes=matrix_nodes)
    m = mcrfpy.Model3D(p)
    r = m.bone_rest
    what = "matrix" if matrix_nodes else "TRS"
    check(close(r[0][0], (1, 2, 3)) and close(r[0][1], (0, 0, h, h), 1e-4) and close(r[0][2], (2, 1, 0.5), 1e-4),
          "%s node: rest of a %r" % (what, r[0]))
    check(close(r[1][1], (h, 0, 0, h), 1e-4), "%s node: rest rotation of b %r" % (what, r[1][1]))
    check(m.bone_parents == (-1, 0), "%s node: parents" % what)

# Repeated names: the name is ambiguous, the index still works
p = write_skinned_gltf(os.path.join(tmp, "dup.gltf"),
                       [("arm", -1, (0, 0, 0), (0, 0, 0, 1), (1, 1, 1)),
                        ("arm", 0, (0, 1, 0), (0, 0, 0, 1), (1, 1, 1))],
                       [((0, 0, 0), (0.1, 0.1, 0.1), 0)])
dup = mcrfpy.Model3D(p)
msg = raises(ValueError, dup.bone_index, "arm")
check(msg is not None and "ambiguous" in msg, "a repeated name is ambiguous (%s)" % msg)

cube = mcrfpy.Model3D.cube()
check(cube.bone_names == () and cube.bone_parents == () and cube.bone_rest == (),
      "a model without a skeleton has no bones")
check(raises(ValueError, cube.bone_index, "x") is not None, "bone_index on a boneless model raises")

if fails:
    print("FAIL: %d" % len(fails))
    sys.exit(1)
print("PASS")
sys.exit(0)
