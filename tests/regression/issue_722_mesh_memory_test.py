"""#722 follow-up: a grid whose mesh does not fit in memory reports it, instead of ending the process.

The size limit bounds the voxels, not the faces: a 3D checkerboard exposes every face of every
solid voxel (a 128-cubed one needs about 3.6 GB of vertices). VoxelGrid::rebuildMesh() used to let
std::bad_alloc escape on the viewport draw path (terminate); now the draw path reports a render
failure and rebuild_mesh() raises MemoryError. Run under an address-space limit just above
the current use; skipped under a sanitizer (it reserves terabytes) or where the limit cannot be set.
"""
import os
import resource
import sys

import mcrfpy

if os.environ.get("ASAN_OPTIONS") or os.environ.get("UBSAN_OPTIONS") or os.environ.get("TSAN_OPTIONS"):
    print("SKIP under a sanitizer: RLIMIT_AS cannot be used")
    print("PASS")
    sys.exit(0)

N = 128
g = mcrfpy.VoxelGrid((N, N, N))
for z in range(N):
    for y in range(N):
        for x in range(N):
            if (x + y + z) & 1:
                g.set(x, y, z, 1)

soft, hard = resource.getrlimit(resource.RLIMIT_AS)
used = int(open("/proc/self/statm").read().split()[0]) * os.sysconf("SC_PAGE_SIZE")
resource.setrlimit(resource.RLIMIT_AS, (used + 300 * 2 ** 20, hard))
results = {}
try:
    for _ in range(2):  # a failed rebuild is retried, not remembered as done
        try:
            g.rebuild_mesh()
            results[len(results)] = "returned"
        except MemoryError:
            results[len(results)] = "MemoryError"
finally:
    resource.setrlimit(resource.RLIMIT_AS, (soft, hard))

ok = all(v == "MemoryError" for v in results.values())
print(results)
if not ok:
    print("FAIL: expected MemoryError from each attempt")
    sys.exit(1)
# the failure left the grid usable: with room again, it meshes
g.fill_box((0, 0, 0), (N - 1, N - 1, N - 1), 0)
g.rebuild_mesh()
assert g.vertex_count == 0
print("PASS")
sys.exit(0)
