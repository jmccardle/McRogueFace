"""#722: VoxelGrid sizes are limited and checked in one place; bad .mcvg data raises.

Before the fix `VoxelGrid.load()` / `from_bytes()` only required each dimension to be > 0
and computed `w * h * d` in size_t, which wraps: a 28-byte file with dimensions
48448661 x 494770 x 769546 (product 2**64 + 4) loaded with a 4-byte buffer, after which
`get()` / `set()` read and wrote the heap far outside it.

Now: every dimension is 1..16384 and width * height * depth is at most 2**28, for the
constructor, `load()` and `from_bytes()` alike; `load()` / `from_bytes()` raise ValueError
(OSError for a file that cannot be read) instead of returning False, and leave the grid
untouched. If a crafted buffer loads anyway (unfixed engine) the test goes on to call
`get()` so that an ASan build reports the memory error, and fails.

Also covered: RLE data that overruns, underruns or is followed by other bytes, a NaN cell
size, Python ints that do not fit a C int (they were truncated), and fill/paste
coordinates near INT_MAX (signed overflow; `fill_sphere` with a huge radius never returned).
"""
import os
import shutil
import struct
import sys
import tempfile

import mcrfpy

MAX_DIM = 16384
MAX_VOXELS = 2 ** 28

failures = []


def check(cond, label):
    if cond:
        print(f"  ok: {label}")
    else:
        print(f"  FAIL: {label}")
        failures.append(label)


def expect(label, fn, exc, needle=None):
    try:
        result = fn()
    except exc as e:
        check(needle is None or needle in str(e), f"{label}: {exc.__name__} mentioning {needle!r} (got: {e})")
        return None
    except Exception as e:
        check(False, f"{label}: raised {type(e).__name__}, expected {exc.__name__}: {e}")
        return None
    check(False, f"{label}: returned {result!r}, expected {exc.__name__}")
    return result


def mcvg(w, h, d, rle, cell=1.0, rle_len=None, materials=b"\x00", tail=b""):
    """A .mcvg image: header, material table (default: none), RLE voxel data."""
    cell_bytes = cell if isinstance(cell, bytes) else struct.pack("<f", cell)
    return (b"MCVG\x01" + struct.pack("<iii", w, h, d) + cell_bytes + materials +
            struct.pack("<I", len(rle) if rle_len is None else rle_len) + rle + tail)


tmp = tempfile.mkdtemp(prefix="issue722_")


def fresh():
    g = mcrfpy.VoxelGrid((1, 1, 1), cell_size=1.0)
    g.set(0, 0, 0, 9)
    return g


def reject_bytes(label, data, needle, probe=None):
    """from_bytes(data) must raise ValueError and leave the grid as it was."""
    g = fresh()
    try:
        result = g.from_bytes(data)
    except ValueError as e:
        check(needle in str(e), f"{label}: ValueError mentioning {needle!r} (got: {e})")
        check(g.size == (1, 1, 1) and g.get(0, 0, 0) == 9, f"{label}: grid untouched")
        return
    except Exception as e:
        check(False, f"{label}: raised {type(e).__name__}, expected ValueError: {e}")
        return
    print(f"  {label}: from_bytes returned {result!r}, size {g.size}", flush=True)
    if result and probe:
        probe(g)
    check(False, f"{label}: from_bytes must raise ValueError")


def probe_out_of_buffer(g):
    # In bounds by the stored dimensions, outside the 4-byte (or empty) buffer.
    print(f"    get(4, 0, 0) = {g.get(4, 0, 0)}", flush=True)
    if os.environ.get("MCRF_722_WRITE"):
        g.set(4, 0, 0, 0)
        print("    set(4, 0, 0, 0) done", flush=True)


print("control: round trips")
g = mcrfpy.VoxelGrid((300, 2, 300), cell_size=0.5)
stone = g.add_material("stone", (128, 128, 128))
g.fill_box((0, 0, 0), (299, 0, 299), stone)        # one run of 90000: longer than the 65790 maximum
g.set(7, 1, 7, 200)                                 # a material id with no palette entry is allowed
blob = g.to_bytes()
h = mcrfpy.VoxelGrid((1, 1, 1))
check(h.from_bytes(blob) is True, "from_bytes() returns True")
check(h.size == (300, 2, 300) and h.cell_size == 0.5, f"size and cell size restored ({h.size})")
check(h.count_non_air() == 90001 and h.get(7, 1, 7) == 200 and h.get(299, 0, 299) == stone, "voxels restored")
check(h.to_bytes() == blob, "to_bytes() of the copy is identical")
path = os.path.join(tmp, "control.mcvg")
check(g.save(path) is True, "save() returns True")
k = mcrfpy.VoxelGrid((1, 1, 1))
check(k.load(path) is True and k.to_bytes() == blob, "load() returns True and restores the grid")
k.rebuild_mesh()
check(k.vertex_count > 0, f"the loaded grid meshes ({k.vertex_count} vertices)")
check(h.get_material(200)["name"] == "air", "an id past the palette reads as air")

print("the reported files")
poc = bytes.fromhex("4d435647019544e302b28c07000abe0b0000803f00020000000400")
check(struct.unpack("<iii", poc[5:17]) == (48448661, 494770, 769546), "PoC dimensions (product 2**64 + 4)")
reject_bytes("advisory PoC: 48448661 x 494770 x 769546", poc, "48448661", probe_out_of_buffer)
reject_bytes("advisory PoC: 4194304 cubed (product wraps to 0)",
             mcvg(4194304, 4194304, 4194304, b""), "4194304", probe_out_of_buffer)
poc_path = os.path.join(tmp, "crafted.mcvg")
with open(poc_path, "wb") as f:
    f.write(poc)
g = fresh()
expect("load() of the PoC file names the file", lambda: g.load(poc_path), ValueError, "crafted.mcvg")
check(g.size == (1, 1, 1), "load() of the PoC file leaves the grid untouched")

print("dimension limits, from a file")
reject_bytes("width 16385", mcvg(MAX_DIM + 1, 1, 1, b"\x01\x00"), "16384")
reject_bytes("65536 x 65536 x 1 (width * height wraps a 32-bit int)", mcvg(65536, 65536, 1, b""), "65536")
reject_bytes("16384 x 16384 x 2 (over the total)", mcvg(MAX_DIM, MAX_DIM, 2, b""), str(MAX_VOXELS))
reject_bytes("width 0", mcvg(0, 1, 1, b""), "dimension")
reject_bytes("height -1", mcvg(1, -1, 1, b""), "dimension")
reject_bytes("depth INT_MIN", mcvg(1, 1, -2 ** 31, b""), "dimension")

print("dimension limits, constructor")
expect("VoxelGrid((16385, 1, 1))", lambda: mcrfpy.VoxelGrid((MAX_DIM + 1, 1, 1)), ValueError, "16384")
expect("VoxelGrid((16384, 16384, 2))", lambda: mcrfpy.VoxelGrid((MAX_DIM, MAX_DIM, 2)), ValueError, str(MAX_VOXELS))
expect("VoxelGrid((0, 1, 1))", lambda: mcrfpy.VoxelGrid((0, 1, 1)), ValueError)
expect("VoxelGrid((1, -1, 1))", lambda: mcrfpy.VoxelGrid((1, -1, 1)), ValueError)
expect("VoxelGrid((2**32 + 1, 1, 1)) (was truncated to 1)", lambda: mcrfpy.VoxelGrid((2 ** 32 + 1, 1, 1)), OverflowError)
expect("VoxelGrid((1, 1, 2**63))", lambda: mcrfpy.VoxelGrid((1, 1, 2 ** 63)), OverflowError)
expect("cell_size nan", lambda: mcrfpy.VoxelGrid((1, 1, 1), cell_size=float("nan")), ValueError, "cell_size")
expect("cell_size inf", lambda: mcrfpy.VoxelGrid((1, 1, 1), cell_size=float("inf")), ValueError, "cell_size")
edge = mcrfpy.VoxelGrid((MAX_DIM, 1, MAX_DIM))
check(edge.size == (MAX_DIM, 1, MAX_DIM), "the largest allowed grid (16384 x 1 x 16384 = 2**28) is created")
edge.set(MAX_DIM - 1, 0, MAX_DIM - 1, 3)
check(edge.get(MAX_DIM - 1, 0, MAX_DIM - 1) == 3 and edge.get(MAX_DIM - 1, 0, MAX_DIM - 2) == 0, "its last voxel is addressable")
del edge

print("voxel data")
ok = mcvg(2, 2, 2, b"\x08\x05")
g = fresh()
check(g.from_bytes(ok) is True and g.count_material(5) == 8, "control: 2x2x2, one run of 8")
reject_bytes("run overruns the grid (9 voxels for 8)", mcvg(2, 2, 2, b"\x09\x05"), "run")
reject_bytes("runs underrun the grid (7 voxels for 8)", mcvg(2, 2, 2, b"\x07\x05"), "voxel")
reject_bytes("data truncated mid-run", mcvg(2, 2, 2, b"\x08"), "truncated")
reject_bytes("bytes after the voxel data", mcvg(2, 2, 2, b"\x08\x05", tail=b"junk"), "length")
reject_bytes("declared length shorter than the data", mcvg(2, 2, 2, b"\x04\x05\x04\x05", rle_len=2), "length")
reject_bytes("declared length longer than the data", mcvg(2, 2, 2, b"\x08\x05", rle_len=400), "length")
reject_bytes("zero-length run", mcvg(2, 2, 2, b"\x00\x05\x08\x05"), "run")
reject_bytes("extended run overruns", mcvg(2, 2, 2, b"\xff\xff\xff\x05"), "run")
reject_bytes("cell size NaN", mcvg(2, 2, 2, b"\x08\x05", cell=struct.pack("<I", 0x7FC00000)), "cell size")
reject_bytes("cell size inf", mcvg(2, 2, 2, b"\x08\x05", cell=float("inf")), "cell size")
reject_bytes("cell size 0", mcvg(2, 2, 2, b"\x08\x05", cell=0.0), "cell size")
reject_bytes("bad magic", b"NOPE" + ok[4:], "MCVG")
reject_bytes("unknown version", ok[:4] + b"\x02" + ok[5:], "version")
reject_bytes("empty", b"", "truncated")
reject_bytes("header only", ok[:12], "truncated")
reject_bytes("material table truncated", mcvg(2, 2, 2, b"\x08\x05", materials=b"\x02\x03\x00abc"), "truncated")
g = fresh()
expect("load() of a missing file", lambda: g.load(os.path.join(tmp, "missing.mcvg")), OSError, "missing.mcvg")

print("coordinates near INT_MAX")
BIG = 2 ** 31 - 1
g = mcrfpy.VoxelGrid((4, 4, 4))
expect("fill_box with 2**32 + 1 (was truncated to 1)", lambda: g.fill_box((0, 0, 0), (2 ** 32 + 1, 0, 0), 1), OverflowError)
expect("paste position 2**40", lambda: g.paste_region(g.copy_region((0, 0, 0), (1, 1, 1)), (2 ** 40, 0, 0)), OverflowError)
check(g.count_non_air() == 0, "nothing was written by the refused calls")
g.fill_sphere((0, 0, 0), BIG, 1)
check(g.count_non_air() == 64, "fill_sphere with radius INT_MAX fills the grid (and returns)")
g.clear()
g.fill_sphere((BIG, BIG, BIG), 3, 1)
g.fill_sphere((-BIG - 1, 0, 0), 3, 1)
check(g.count_non_air() == 0, "fill_sphere centred at INT_MAX / INT_MIN writes nothing")
g.fill_cylinder((1, BIG - 1, 1), 1, BIG, 1)
g.fill_cylinder((1, -BIG - 1, 1), BIG, 5, 1)
check(g.count_non_air() == 0, "fill_cylinder far above / below the grid writes nothing")
g.fill_cylinder((1, -5, 1), BIG, BIG, 2)
check(g.count_material(2) == 64, "fill_cylinder with INT_MAX radius and height fills the grid")
region = g.copy_region((0, 0, 0), (3, 3, 3))
g.clear()
g.paste_region(region, (BIG, BIG, BIG))
g.paste_region(region, (-BIG - 1, 0, 0))
check(g.count_non_air() == 0, "paste at INT_MAX / INT_MIN writes nothing")
g.paste_region(region, (2, 2, 2))
check(g.count_non_air() == 8, "paste overlapping one corner writes the overlap")
g.clear()
g.fill_box_hollow((-BIG - 1, -BIG - 1, -BIG - 1), (BIG, BIG, BIG), 1, thickness=BIG)
check(g.count_non_air() == 63 and g.get(0, 0, 0) == 0,
      "fill_box_hollow over the whole int range, thickness INT_MAX: the interior is (-1..0) cubed")
g.clear()
g.fill_box_hollow((0, 0, 0), (3, 3, 3), 1)
check(g.count_non_air() == 56, "control: 4x4x4 hollow box has 56 wall voxels")
for bad in (float("inf"), float("nan"), 1e30, -1e30):
    expect(f"fill_noise scale {bad}", lambda: g.fill_noise((0, 0, 0), (3, 3, 3), 1, scale=bad), ValueError, "scale")
expect("fill_noise threshold nan", lambda: g.fill_noise((0, 0, 0), (3, 3, 3), 1, threshold=float("nan")), ValueError, "threshold")
g.clear()
g.fill_noise((0, 0, 0), (3, 3, 3), 1, threshold=-1.0, scale=0.1, seed=3)
check(g.count_non_air() == 64, "control: fill_noise below every noise value fills the box")

print("navigation projection with a huge headroom (signed overflow in ref + headroom)")
nav = mcrfpy.VoxelGrid((3, 4, 3))
nav.fill_box((0, 0, 0), (2, 1, 2), 1)
for headroom in (0, 1, 2, 3, BIG - 1, BIG):
    for xz in ((0, 0), (1, 1), (2, 2)):
        info = nav.project_column(xz[0], xz[1], headroom=headroom)
        check(isinstance(info, dict), f"project_column{xz} headroom {headroom} returns a dict")
check(nav.project_column(1, 1, headroom=2)["walkable"] is True, "control: headroom 2 over a 2-high slab is walkable")
check(nav.project_column(1, 1, headroom=BIG)["walkable"] is False, "headroom INT_MAX finds no floor (not walkable)")
expect("headroom 2**31", lambda: nav.project_column(1, 1, headroom=2 ** 31), OverflowError)
expect("headroom -1", lambda: nav.project_column(1, 1, headroom=-1), ValueError, "headroom")

shutil.rmtree(tmp, ignore_errors=True)
if failures:
    print(f"FAIL: {len(failures)} check(s)")
    for f in failures:
        print(f"  - {f}")
    sys.exit(1)
print("PASS")
sys.exit(0)
