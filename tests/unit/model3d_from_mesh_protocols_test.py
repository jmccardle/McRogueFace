"""#656 / #621: Model3D.from_mesh number protocols, normals= and buffer input.

Numbers are anything with __float__ / __index__ (numpy scalars are such types; numpy itself is
not installed in the embedded interpreter, so lightweight stand-in classes are used).
"""
import array
import math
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


class Idx:
    """Like numpy.int64: __index__ (and __int__), not an int."""
    def __init__(self, v): self.v = v
    def __index__(self): return self.v
    def __int__(self): return self.v


class Flt:
    """Like numpy.float32: __float__ only."""
    def __init__(self, v): self.v = v
    def __float__(self): return float(self.v)


class IdxFlt(Flt):
    """Like numpy.int64 used as a coordinate: __index__ and __float__."""
    def __init__(self, v): super().__init__(v); self.i = v
    def __index__(self): return self.i


class Opaque:
    pass


# --- 1. numpy-like numbers -----------------------------------------------------------------
ref = M.from_mesh([(0, 0, 0), (2, 0, 0), (0, 3, 0)], [(0, 1, 2)])
m = M.from_mesh([(Flt(0), Flt(0), Flt(0)), (Flt(2), IdxFlt(0), Flt(0)), (IdxFlt(0), Flt(3.0), Flt(0))],
                [(Idx(0), Idx(1), Idx(2))])
check(m.bounds == ref.bounds and m.vertex_count == 3, "__float__/__index__ numbers build the same mesh: %s" % (m.bounds,))
m = M.from_mesh([(0, 0, 0), (2, 0, 0), (0, 3, 0)], [[Idx(0), Idx(1), Idx(2)]], face_colors=(255, 0, 0))
check(m.triangle_count == 1, "__index__ face indices")
m = M.from_mesh([(0, 0, 0), (1, 0, 0), (0, 1, 0)], [(0, 1, 2)], uvs=[[(Flt(0), Flt(0)), (Flt(1), Flt(0)), (Flt(0), Flt(1))]])
check(m.triangle_count == 1, "__float__ uvs")

raises(ValueError, lambda: M.from_mesh([(0, 0, 0), (1, 0, 0), (Flt(float("nan")), 1, 0)], [(0, 1, 2)]), "vertices[2]")
raises(ValueError, lambda: M.from_mesh([(0, 0, 0), (1, Flt(float("inf")), 0), (0, 1, 0)], [(0, 1, 2)]), "vertices[1]")
raises(IndexError, lambda: M.from_mesh([(0, 0, 0), (1, 0, 0), (0, 1, 0)], [(0, 1, Idx(3))]), "faces[0][2]", "3")
raises(IndexError, lambda: M.from_mesh([(0, 0, 0), (1, 0, 0), (0, 1, 0)], [(0, 1, Idx(-1))]), "faces[0][2]")
raises(IndexError, lambda: M.from_mesh([(0, 0, 0), (1, 0, 0), (0, 1, 0)], [(0, 1, Idx(1 << 70))]), "faces[0][2]")
raises(TypeError, lambda: M.from_mesh([(0, 0, 0), (1, 0, 0), (0, 1, 0)], [(0, 1, 2.0)]), "faces[0][2]", "float")
raises(TypeError, lambda: M.from_mesh([(0, 0, 0), (1, 0, 0), (0, 1, 0)], [(0, 1, Flt(2))]), "faces[0][2]")
raises(TypeError, lambda: M.from_mesh([(0, 0, 0), (1, 0, 0), (0, 1, 0)], [(0, 1, Opaque())]), "faces[0][2]")
raises(TypeError, lambda: M.from_mesh([(0, 0, 0), (1, 0, 0), (Opaque(), 1, 0)], [(0, 1, 2)]), "vertices[2]", "Opaque")
raises(TypeError, lambda: M.from_mesh([(0, 0, 0), (1, 0, 0), ("1", 1, 0)], [(0, 1, 2)]), "vertices[2]")

# --- 2. normals= validation ----------------------------------------------------------------
Q = [(-1, -1, 0), (1, -1, 0), (1, 1, 0), (-1, 1, 0)]
Z = (0, 0, 1)
m = M.from_mesh(Q, [(0, 1, 2, 3)], normals=[Z, Z, (Flt(0), Flt(0), Flt(1)), Z])
check(m.vertex_count == 4, "normals= accepts __float__ numbers")
M.from_mesh(Q, [(0, 1, 2, 3)], normals=[Z] * 4, smooth=False)
check(True, "normals= with smooth=False is fine")
raises(ValueError, lambda: M.from_mesh(Q, [(0, 1, 2, 3)], normals=[Z] * 4, smooth=True), "normals", "smooth")
raises(ValueError, lambda: M.from_mesh(Q, [(0, 1, 2, 3)], normals=[Z] * 3), "normals", "3", "4")
raises(ValueError, lambda: M.from_mesh(Q, [(0, 1, 2, 3)], normals=[Z] * 5), "normals", "5", "4")
raises(ValueError, lambda: M.from_mesh(Q, [(0, 1, 2, 3)], normals=[Z, Z, (0, float("nan"), 1), Z]), "normals[2]")
raises(ValueError, lambda: M.from_mesh(Q, [(0, 1, 2, 3)], normals=[Z, (0, 0, 0), Z, Z]), "normals[1]", "zero")
raises(ValueError, lambda: M.from_mesh(Q, [(0, 1, 2, 3)], normals=[Z, Z, Z, (0, 1)]), "normals[3]")
raises(TypeError, lambda: M.from_mesh(Q, [(0, 1, 2, 3)], normals=[Z, Z, Z, (0, 1, "a")]), "normals[3]")
raises(TypeError, lambda: M.from_mesh(Q, [(0, 1, 2, 3)], normals=5), "normals")

if failures:
    print("FAILED: %d" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
