"""#796: a skeleton bigger than the skinning shader's bone array is refused at load.

The shader holds 64 bone matrices (u_bones[64]). A glTF skin with 65 joints used to load and
skin every vertex weighted to joint 64+ out of range; a vertex joint index naming no joint did
the same. Both raise ValueError at Model3D(path) now; 64 joints load.
"""
import os
import sys
import tempfile

import mcrfpy

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "unit"))
from _skin_gltf import write_skinned_gltf  # noqa: E402

tmp = tempfile.mkdtemp(prefix="mcrf796_")
fails = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        fails.append(msg)


def chain(n):
    # n bones in a chain up +Y, one small box on the last
    return [("b%d" % i, i - 1, (0.0, 0.1 if i else 0.0, 0.0), (0, 0, 0, 1), (1, 1, 1))
            for i in range(n)]


def load(name, bones, joint=0, joint_override=None):
    path = os.path.join(tmp, name)
    write_skinned_gltf(path, bones, [((0, 0, 0), (0.1, 0.1, 0.1), joint)],
                       joint_override=joint_override)
    return mcrfpy.Model3D(path)


m = load("j64.gltf", chain(64), joint=63)
check(m.has_skeleton and m.bone_count == 64, "64 joints load (bone_count %d)" % m.bone_count)

try:
    load("j65.gltf", chain(65))
    check(False, "65 joints raise ValueError")
except ValueError as e:
    check("65" in str(e) and "64" in str(e), "65 joints: ValueError naming count and limit (%s)" % e)

try:
    load("bad_index.gltf", chain(3), joint_override=3)
    check(False, "a vertex joint index >= joint count raises ValueError")
except ValueError as e:
    check("joint 3" in str(e) and "3 joints" in str(e),
          "vertex joint index 3 of 3 joints: ValueError (%s)" % e)

# A file that cannot be read is still a RuntimeError (not the file's content)
try:
    mcrfpy.Model3D(os.path.join(tmp, "missing.glb"))
    check(False, "a missing file raises")
except RuntimeError:
    check(True, "a missing file is still RuntimeError")
except ValueError as e:
    check(False, "a missing file is RuntimeError, got ValueError %s" % e)

if fails:
    print("FAIL: %d check(s)" % len(fails))
    sys.exit(1)
print("PASS")
sys.exit(0)
