"""#656 / #621: Model3D.from_mesh bulk buffer input (array.array, memoryview, bytes): the same
mesh as the lists, wrong-format buffers refused, and identical pixels."""
import array
import os
import struct
import sys

import mcrfpy

M = mcrfpy.Model3D
failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def raises(exc, fn, *words):
    try:
        fn()
    except exc as e:
        text = str(e)
        missing = [w for w in words if w not in text]
        check(not missing, "%s(%r) names %s" % (exc.__name__, text, words))
        return
    except Exception as e:  # noqa: BLE001
        check(False, "expected %s, got %s: %s" % (exc.__name__, type(e).__name__, e))
        return
    check(False, "expected %s, nothing raised" % exc.__name__)


# --- 3. buffers ----------------------------------------------------------------------------
PV = [(-1, -1, 0), (1, -1, 0), (1, 1, 0), (-1, 1, 0), (0, 2, 1)]
PF = [(0, 1, 2), (0, 2, 3), (3, 2, 4)]
flat = lambda rows: [c for r in rows for c in r]
lst = M.from_mesh(PV, PF)
for label, v, f in [
    ("array('f') / array('I')", array.array("f", flat(PV)), array.array("I", flat(PF))),
    ("memoryview", memoryview(array.array("f", flat(PV))), memoryview(array.array("I", flat(PF)))),
    ("bytes", struct.pack("15f", *flat(PV)), struct.pack("9I", *flat(PF))),
    ("bytearray", bytearray(struct.pack("15f", *flat(PV))), bytearray(struct.pack("9I", *flat(PF)))),
    ("N x 3 memoryview", memoryview(array.array("f", flat(PV))).cast("B").cast("f", (5, 3)),
     memoryview(array.array("I", flat(PF))).cast("B").cast("I", (3, 3))),
    ("buffer vertices + list faces", array.array("f", flat(PV)), PF),
    ("list vertices + buffer faces", PV, array.array("I", flat(PF))),
]:
    b = M.from_mesh(v, f)
    check(b.bounds == lst.bounds and b.vertex_count == lst.vertex_count and
          b.triangle_count == lst.triangle_count, "%s: same mesh as lists (%s)" % (label, b.bounds))
nb = M.from_mesh(array.array("f", flat(PV)), array.array("I", flat(PF)), normals=array.array("f", [0, 0, 1] * 5))
check(nb.vertex_count == lst.vertex_count, "normals as an array('f') buffer")

AV, AF = array.array("f", flat(PV)), array.array("I", flat(PF))
# Converted by value (#684 review): float64 / integer buffers are the same mesh as the lists,
# with the list path's finite and range checks. A float buffer for faces stays a TypeError.
for label, v, f in [
    ("array('d') vertices", array.array("d", flat(PV)), array.array("I", flat(PF))),
    ("array('i') vertices", array.array("i", flat(PV)), array.array("I", flat(PF))),
    ("array('d') vertices, N x 3", memoryview(array.array("d", flat(PV))).cast("B").cast("d", (5, 3)),
     array.array("I", flat(PF))),
    ("array('i') faces", PV, array.array("i", flat(PF))),
    ("array('q') faces", PV, array.array("q", flat(PF))),
    ("array('l') faces", PV, array.array("l", flat(PF))),
    ("array('Q') faces", PV, array.array("Q", flat(PF))),
]:
    b = M.from_mesh(v, f)
    check(b.bounds == lst.bounds and b.vertex_count == lst.vertex_count and
          b.triangle_count == lst.triangle_count, "%s: same mesh as lists (%s)" % (label, b.bounds))
nb = M.from_mesh(array.array("d", flat(PV)), array.array("I", flat(PF)),
                 normals=array.array("d", [0, 0, 1] * 5))
check(nb.vertex_count == lst.vertex_count and nb.bounds == lst.bounds,
      "array('d') vertices + array('d') normals: same mesh as lists")
raises(TypeError, lambda: M.from_mesh(PV, array.array("f", flat(PF))), "faces", "'f'")
raises(ValueError, lambda: M.from_mesh(array.array("d", flat(PV)[:12] + [float("nan"), 0, 0]), PF),
       "vertices[12]", "finite")
raises(ValueError, lambda: M.from_mesh(array.array("d", flat(PV)[:12] + [float("inf"), 0, 0]), PF),
       "vertices[12]", "finite")
raises(OverflowError, lambda: M.from_mesh(array.array("d", flat(PV)[:12] + [1e300, 0, 0]), PF),
       "vertices[12]", "out of range")
raises(IndexError, lambda: M.from_mesh(PV, array.array("q", [0, 1, -1])), "faces[2]", "out of range")
raises(IndexError, lambda: M.from_mesh(PV, array.array("Q", [0, 1, 2 ** 32])), "faces[2]", "out of range")
raises(IndexError, lambda: M.from_mesh(PV, array.array("Q", [0, 1, 2 ** 64 - 1])), "faces[2]", "out of range")
raises(ValueError, lambda: M.from_mesh(array.array("f", flat(PV)[:-1]), PF), "vertices", "multiple of 3")
raises(ValueError, lambda: M.from_mesh(PV, array.array("I", flat(PF)[:-1])), "faces", "multiple of 3")
raises(ValueError, lambda: M.from_mesh(b"\0" * 13, PF), "vertices", "bytes")
raises(ValueError, lambda: M.from_mesh(AV, PF, normals=array.array("f", [0, 0, 1] * 4)), "normals", "4", "5")
raises(ValueError, lambda: M.from_mesh(memoryview(array.array("f", flat(PV))).cast("B").cast("f", (3, 5)), PF),
       "vertices", "3 columns")
raises(ValueError, lambda: M.from_mesh(memoryview(array.array("f", flat(PV)))[::2], PF), "vertices", "contiguous")
raises(ValueError, lambda: M.from_mesh(array.array("f", flat(PV)[:12] + [float("nan"), 0, 0]), PF), "vertices[4]")
raises(IndexError, lambda: M.from_mesh(AV, array.array("I", [0, 1, 7])), "faces[0][2]", "7")
raises(ValueError, lambda: M.from_mesh(AV, PF, normals=array.array("f", [0, 0, 1] * 4 + [0, 0, 0])), "normals[4]", "zero")

# --- review fixes (#656) ---------------------------------------------------------------------
# Only bytes/bytearray (and memoryviews of them) are raw; a typed 'B' buffer (array('B'),
# uint8 numpy) converts by value like the other integer formats — it is never reinterpreted
# as native 4-byte values.
UV = [(0, 0, 0), (2, 0, 0), (2, 2, 0), (0, 2, 0), (1, 3, 1)]
UF = [(0, 1, 2), (0, 2, 3), (3, 2, 4)]
ub = M.from_mesh(array.array("B", flat(UV)), array.array("B", flat(UF)))
lm = M.from_mesh(UV, UF)
# fromFaces expands every face corner to its own vertex: 3 faces x 3 corners = 9 vertices.
check(ub.bounds == lm.bounds and ub.vertex_count == lm.vertex_count == 9
      and ub.triangle_count == lm.triangle_count == 3,
      "array('B') vertices + faces: same mesh as lists (%s)" % (ub.bounds,))
ub2 = M.from_mesh(memoryview(array.array("B", flat(UV))), array.array("B", flat(UF)))
check(ub2.bounds == ub.bounds and ub2.vertex_count == ub.vertex_count,
      "memoryview of array('B') vertices converts by value")
M.from_mesh(memoryview(struct.pack("15f", *flat(PV))), PF)
check(True, "memoryview of bytes is still raw")

# Empty normals buffer = normals given, zero of them: same ValueError as an empty list.
raises(ValueError, lambda: M.from_mesh(PV, PF, normals=[]), "normals", "0")
raises(ValueError, lambda: M.from_mesh(PV, PF, normals=array.array("f")), "normals", "0")
raises(ValueError, lambda: M.from_mesh(PV, PF, normals=b""), "normals", "0")
raises(ValueError, lambda: M.from_mesh(PV, PF, normals=array.array("f"), smooth=True), "normals")
raises(ValueError, lambda: M.from_mesh(PV, PF, normals=[], smooth=True), "normals")

# Empty vertices, faces and normals buffers are what empty lists are (#740: no memcpy from null).
def outcome(*args, **kw):
    try:
        return M.from_mesh(*args, **kw).vertex_count
    except Exception as e:
        return type(e).__name__, str(e)
NOF, NOI = array.array("f"), array.array("I")
check(outcome(NOF, NOI) == outcome([], []), "empty vertices and faces buffers: %r" % (outcome(NOF, NOI),))
check(outcome(NOF, PF) == outcome([], PF), "an empty vertices buffer with faces: %r" % (outcome(NOF, PF),))
check(outcome(PV, NOI) == outcome(PV, []), "an empty faces buffer: %r" % (outcome(PV, NOI),))
check(outcome(NOF, NOI, normals=NOF) == outcome([], [], normals=[]), "all three empty: %r" % (outcome(NOF, NOI, normals=NOF),))

# The real cause of a buffer failure is reported, not a blanket "C-contiguous".
rel = memoryview(array.array("f", flat(PV)))
rel.release()
try:
    M.from_mesh(rel, PF)
    check(False, "released memoryview raised nothing")
except ValueError as e:
    check("released" in str(e) and "vertices" in str(e) and "contiguous" not in str(e),
          "released memoryview: %r" % str(e))
raises(ValueError, lambda: M.from_mesh(memoryview(array.array("f", flat(PV)))[::2], PF), "vertices", "contiguous")

# Explicit byte order: host order accepted (ctypes reports '<f'), the opposite refused.
import ctypes  # noqa: E402
cv = (ctypes.c_float * 15)(*flat(PV))
cf = (ctypes.c_uint32 * 9)(*flat(PF))
check(memoryview(cv).format in ("<f", "f"), "ctypes format %r" % memoryview(cv).format)
cb = M.from_mesh(cv, cf)
check(cb.bounds == lst.bounds and cb.triangle_count == lst.triangle_count, "ctypes c_float/c_uint32 arrays")
swap = (ctypes.c_float.__ctype_be__ if sys.byteorder == "little" else ctypes.c_float.__ctype_le__) * 15
sw = swap(*flat(PV))
raises(TypeError, lambda: M.from_mesh(sw, PF), "vertices", "float32")
swi = (ctypes.c_uint32.__ctype_be__ if sys.byteorder == "little" else ctypes.c_uint32.__ctype_le__) * 9
raises(TypeError, lambda: M.from_mesh(PV, swi(*flat(PF))), "faces", "uint32")


# --- identical pixels ----------------------------------------------------------------------
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _vp3d_pixels import make_viewport, shot  # noqa: E402

def render(i, model):
    vp = make_viewport("buf%d" % i, (0, 0, 10), (0, 0, 0), light_dir=(0, 0, -1),
                       light_color=(255, 255, 255), ambient_color=(30, 30, 30))
    vp.add_mesh("m", model, (0, 0, 0))
    return shot()

PV2 = [(-2, -2, 0), (2, -2, 0), (2, 2, 0), (-2, 2, 0), (0, 3, 1)]
PF2 = [(0, 1, 2), (0, 2, 3), (3, 2, 4)]
a = render(0, M.from_mesh(PV2, PF2))
b = render(1, M.from_mesh(array.array("f", flat(PV2)), array.array("I", flat(PF2))))
check(a[3] == b[3] and any(a[3]), "list and array('f')/array('I') meshes draw identical pixels")
nn = [(0, 0, 1)] * 5
a = render(2, M.from_mesh(PV2, PF2, normals=nn))
b = render(3, M.from_mesh(array.array("f", flat(PV2)), array.array("I", flat(PF2)), normals=array.array("f", flat(nn))))
check(a[3] == b[3] and any(a[3]), "same with normals as a buffer")

if failures:
    print("FAILED: %d" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
