"""#791 benchmark: posing 54 bones every frame through Entity3D.set_bone_poses().

An octopus-shaped skeleton (6 body bones in a chain, 8 arms of 6 bones from the first body
bone: 54 bones) skins one box per bone. Each frame computes a wave over every bone in Python
into float32 buffers (array('f')) and hands them over in one set_bone_poses() call.

Reports, per frame:
  compute  the Python wave math filling the buffers (the game's cost, for scale)
  call     set_bone_poses() alone (reading and checking the buffers, stopping no animation)

Sampling the pose at draw time is not measured here: a headless frame draws only for a
screenshot, which costs far more (PNG encoding, llvmpipe) than the sampling; use
`make callgrind SCRIPT=...` with a windowed run for that.

Run:  cd build && xvfb-run -a ./mcrogueface --headless --exec ../tests/benchmarks/bone_pose_bench.py
"""
import array
import math
import os
import sys
import tempfile
import time

import mcrfpy

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "unit"))
from _skin_gltf import write_skinned_gltf  # noqa: E402

FRAMES = 2000
IDENT = (0.0, 0.0, 0.0, 1.0)

bones, boxes = [], []
for i in range(6):                                   # body: a chain up +Y
    bones.append(("body%d" % i, i - 1, (0.0, 0.3 if i else 0.0, 0.0), IDENT, (1, 1, 1)))
    boxes.append(((0.0, 0.3 * i + 0.15, 0.0), (0.3, 0.15, 0.3), i))
for a in range(8):                                   # arms: 6 bones each, out from body0
    ang = a * math.pi / 4
    dx, dz = math.cos(ang) * 0.25, math.sin(ang) * 0.25
    for k in range(6):
        parent = 0 if k == 0 else len(bones) - 1
        bones.append(("arm%d_%d" % (a, k), parent, (dx, 0.0, dz), IDENT, (1, 1, 1)))
        j = len(bones) - 1
        boxes.append(((dx * (k + 1), 0.0, dz * (k + 1)), (0.06, 0.06, 0.06), j))
assert len(bones) == 54

path = os.path.join(tempfile.mkdtemp(prefix="mcrf_bonebench_"), "octopus.gltf")
model = mcrfpy.Model3D(write_skinned_gltf(path, bones, boxes))

scene = mcrfpy.Scene("bonebench")
vp = mcrfpy.Viewport3D(pos=(0, 0), size=(320, 240), render_resolution=(320, 240),
                       camera_pos=(0.0, 2.0, -4.0), camera_target=(0.0, 0.5, 0.0))
scene.children.append(vp)
scene.activate()
e = mcrfpy.Entity3D(model=model)
vp.entities.append(e)
e.world_x, e.world_y, e.world_z = 0.0, 0.0, 0.0

indices = array.array("I", range(54))
rotations = array.array("f", [0.0] * (54 * 4))


def fill(t):
    for j in range(54):
        h = 0.25 * math.sin(t * 3.0 + j * 0.4)
        rotations[j * 4 + 0] = math.sin(h)
        rotations[j * 4 + 1] = 0.0
        rotations[j * 4 + 2] = 0.0
        rotations[j * 4 + 3] = math.cos(h)


t0 = time.perf_counter()
for f in range(FRAMES):
    fill(f / 60.0)
compute = (time.perf_counter() - t0) / FRAMES

t0 = time.perf_counter()
for f in range(FRAMES):
    e.set_bone_poses(indices, rotations=rotations)
call = (time.perf_counter() - t0) / FRAMES

print("bone_pose_bench: 54 bones, set_bone_poses() with float32 buffers")
print("  compute (Python wave math): %8.2f us/frame" % (compute * 1e6))
print("  set_bone_poses() call:      %8.2f us/frame" % (call * 1e6))
sys.exit(0)
