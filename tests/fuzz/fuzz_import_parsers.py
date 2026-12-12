"""fuzz_import_parsers - Tiled/LDtk external file parser fuzzing (#312, Tier A).

External file parsers are historically the highest-yield fuzz target. This
drives the three loaders that ingest untrusted XML/JSON from disk:

    mcrfpy.TileSetFile(path)   -- .tsx (XML) / .tsj / .json
    mcrfpy.TileMapFile(path)   -- .tmx (XML) / .tmj / .json
    mcrfpy.LdtkProject(path)   -- .ldtk (JSON)

All three take a filesystem PATH (verified: src/tiled/PyTileSetFile.cpp:20,
src/tiled/PyTileMapFile.cpp:22, src/ldtk/PyLdtkProject.cpp:24 -- each parses
"s"). So each iteration writes the fuzzer bytes to a temp file with a
format-appropriate extension, then loads it.

Input layout: byte[0] selects the loader/extension (see LOADERS); the rest is
the file body. Seeds are built as bytes([selector]) + <fixture file bytes> so
libFuzzer mutates real .tsx/.tmx/.tmj/.ldtk content (see tests/fuzz/seeds/).

After a successful load the parsed object's properties, lookups, and dynamic
IntEnum builders (terrain_enum) are exercised, and so is everything that
CONSUMES the parsed data (#721, #722, #723 -- three memory-safety bugs sat
behind a successful load, where this target used to stop):

    AutoRuleSet.resolve() / apply()        -- rule size vs. pattern (#721)
    TileMapFile.apply_to_tile_layer()      -- tile count vs. layer size (#723)
    WangSet.resolve() / apply(), TileSetFile.to_texture()
    VoxelGrid.from_bytes() / load(), then get/set at the corners, both meshers,
        project_column, copy/paste and a to_bytes() round trip (#722)

Maps are written into a private directory that also holds the tracked tileset
fixtures, so a mutated map that still names `test_tileset.tsx` loads (written
to a bare /tmp path, every map with a tileset failed to load and nothing after
the parse ran).

A few invariants are asserted; an AssertionError calls os.abort() so libFuzzer
records the input (as fuzz_drawable_tree.py does).

Contract: fuzz_one_input(data: bytes) -> None.
"""

import os
import shutil
import zlib

import mcrfpy

import fuzz_common

from fuzz_common import ByteStream, EXPECTED_EXCEPTIONS, safe_reset

# The loaders wrap std::exceptions (malformed file, unresolvable external
# tileset reference, etc.) in PyExc_IOError == OSError, which the shared
# EXPECTED_EXCEPTIONS tuple does not include. Swallow it here: a parse failure
# on garbage input is the expected outcome, not a bug.
PARSER_EXPECTED = EXPECTED_EXCEPTIONS + (OSError,)

def _load_voxels(path):
    """VoxelGrid.load(path) and from_bytes(the same bytes) must agree."""
    with open(path, "rb") as fh:
        body = fh.read()
    by_path = mcrfpy.VoxelGrid((1, 1, 1))
    by_bytes = mcrfpy.VoxelGrid((1, 1, 1))
    try:
        by_bytes.from_bytes(body)
    except ValueError:
        try:
            by_path.load(path)
        except (ValueError, OSError):
            raise
        _require(False, "load() accepted what from_bytes() refused")
    by_path.load(path)
    _require(by_path.size == by_bytes.size, "load() and from_bytes() disagree on size")
    return by_bytes


# (extension, loader-callable). byte[0] % len(LOADERS) selects one. Append only: the seeds'
# selector bytes are indices into this tuple.
LOADERS = (
    ("tsx", lambda p: mcrfpy.TileSetFile(p)),
    ("tmx", lambda p: mcrfpy.TileMapFile(p)),
    ("tmj", lambda p: mcrfpy.TileMapFile(p)),
    ("ldtk", lambda p: mcrfpy.LdtkProject(p)),
    ("tsj", lambda p: mcrfpy.TileSetFile(p)),
    ("json", lambda p: mcrfpy.TileMapFile(p)),
    ("mcvg", _load_voxels),
)

# A private directory per process, holding the tileset fixtures a map may reference.
_TMP_DIR = os.path.join(os.environ.get("TMPDIR", "/tmp"), "mcrf_fuzz_parser_%d" % os.getpid())
_TMP_BASE = os.path.join(_TMP_DIR, "input")
_FIXTURES = os.path.join(os.path.dirname(os.path.abspath(fuzz_common.__file__)), "..", "assets", "tiled")
_ready = False


def _prepare_dir():
    global _ready
    if _ready:
        return
    os.makedirs(_TMP_DIR, exist_ok=True)
    for name in ("test_tileset.tsx", "test_tileset.tsj", "test_tileset.png"):
        src = os.path.join(_FIXTURES, name)
        if os.path.exists(src):
            shutil.copy(src, os.path.join(_TMP_DIR, name))
    _ready = True


def _require(cond, what):
    """An invariant of the engine. A failure is a finding: abort so libFuzzer keeps the input."""
    if not cond:
        import sys
        sys.stderr.write("fuzz_import_parsers: INVARIANT VIOLATED: %s\n" % what)
        sys.stderr.flush()
        os.abort()


def _maps(stream, values=(0, 1, 2, 3)):
    """A few small DiscreteMaps: uniform fills and a mixed one, sizes from the stream."""
    out = []
    for _ in range(3):
        w = stream.int_in_range(1, 9)
        h = stream.int_in_range(1, 9)
        dm = mcrfpy.DiscreteMap((w, h), fill=stream.pick_one(values) or 0)
        for _ in range(stream.int_in_range(0, 12)):
            dm.set(stream.int_in_range(0, w - 1), stream.int_in_range(0, h - 1),
                   stream.pick_one(values) or 0)
        out.append((w, h, dm))
    return out


def _read_seq(obj, names):
    """Read a list of property names, swallowing expected errors."""
    for name in names:
        try:
            _ = getattr(obj, name)
        except EXPECTED_EXCEPTIONS:
            pass


def exercise_tileset(stream, ts):
    _read_seq(ts, ("name", "tile_width", "tile_height", "tile_count", "columns",
                   "margin", "spacing", "image_source", "properties", "wang_sets"))
    # tile_info over a few ids including out-of-range
    for _ in range(stream.int_in_range(0, 4)):
        try:
            ts.tile_info(stream.int_in_range(-5, 4096))
        except EXPECTED_EXCEPTIONS:
            pass
    # Walk wang sets; terrain_enum builds a Python IntEnum from parsed colors.
    try:
        for ws in ts.wang_sets[:4]:
            _read_seq(ws, ("name", "type", "color_count", "colors"))
            try:
                ws.terrain_enum()
            except EXPECTED_EXCEPTIONS:
                pass
            # Consumers of the parsed wang table.
            for w, h, dm in _maps(stream, tuple(range(0, min(ws.color_count, 6) + 2))):
                try:
                    out = ws.resolve(dm)
                    _require(len(out) == w * h, "WangSet.resolve length")
                    _require(all(t >= -1 for t in out), "WangSet.resolve gave a tile id below -1")
                    layer = mcrfpy.TileLayer(name="w", grid_size=(stream.int_in_range(1, 9), stream.int_in_range(1, 9)))
                    ws.apply(dm, layer)
                except EXPECTED_EXCEPTIONS:
                    pass
    except EXPECTED_EXCEPTIONS:
        pass
    # Texture from the parsed geometry (tile size 0, a missing image, ...).
    try:
        ts.to_texture()
    except PARSER_EXPECTED:
        pass


def exercise_tilemap(stream, tm):
    _read_seq(tm, ("width", "height", "tile_width", "tile_height", "orientation",
                   "properties", "tileset_count", "tile_layer_names",
                   "object_layer_names"))
    try:
        for i in range(min(tm.tileset_count, 4)):
            try:
                tm.tileset(i)
            except EXPECTED_EXCEPTIONS:
                pass
    except EXPECTED_EXCEPTIONS:
        pass
    try:
        for name in list(tm.tile_layer_names)[:3]:
            try:
                gids = tm.tile_layer_data(name)
            except EXPECTED_EXCEPTIONS:
                continue
            # The consumer of the parsed gids (#723): into targets smaller than, equal to
            # and larger than the map, against every tileset.
            sizes = ((1, 1), (stream.int_in_range(1, 12), stream.int_in_range(1, 12)),
                     (min(max(tm.width, 1), 96), min(max(tm.height, 1), 96)),
                     (min(max(tm.width, 1), 96) + 3, min(max(tm.height, 1), 96) + 3))
            for index in range(-1, min(tm.tileset_count, 3) + 1):
                for size in sizes:
                    try:
                        layer = mcrfpy.TileLayer(name="t", grid_size=size)
                        tm.apply_to_tile_layer(layer, name, tileset_index=index)
                        _require(layer.at(size[0] - 1, size[1] - 1) >= -1, "applied cell below -1")
                    except EXPECTED_EXCEPTIONS:
                        pass
            for gid in gids[:8]:
                try:
                    ts_index, local = tm.resolve_gid(gid)
                    _require(ts_index < tm.tileset_count, "resolve_gid tileset index out of range")
                except EXPECTED_EXCEPTIONS:
                    pass
    except EXPECTED_EXCEPTIONS:
        pass
    for _ in range(stream.int_in_range(0, 4)):
        try:
            tm.resolve_gid(stream.int_in_range(-5, 1 << 20))
        except EXPECTED_EXCEPTIONS:
            pass
    try:
        for name in list(tm.object_layer_names)[:3]:
            try:
                tm.object_layer(name)
            except EXPECTED_EXCEPTIONS:
                pass
    except EXPECTED_EXCEPTIONS:
        pass


def exercise_ldtk(stream, proj):
    _read_seq(proj, ("version", "tileset_names", "ruleset_names", "level_names",
                     "enums"))
    try:
        for name in list(proj.tileset_names)[:3]:
            try:
                proj.tileset(name)
            except EXPECTED_EXCEPTIONS:
                pass
    except EXPECTED_EXCEPTIONS:
        pass
    try:
        for name in list(proj.ruleset_names)[:3]:
            try:
                rs = proj.ruleset(name)
                _read_seq(rs, ("name", "grid_size", "value_count", "values",
                               "rule_count", "group_count"))
                try:
                    rs.terrain_enum()
                except EXPECTED_EXCEPTIONS:
                    pass
                # The consumers of the parsed rules (#721).
                values = (0, 1, 2) + tuple(v["value"] & 0xFF for v in rs.values[:6])
                for w, h, dm in _maps(stream, values):
                    try:
                        seed = stream.u32()
                        out = rs.resolve(dm, seed=seed)
                        _require(len(out) == w * h, "AutoRuleSet.resolve length")
                        _require(out == rs.resolve(dm, seed=seed), "AutoRuleSet.resolve is not deterministic")
                        _require(all(t >= -1 for t in out), "AutoRuleSet.resolve gave a tile id below -1")
                        layer = mcrfpy.TileLayer(name="r", grid_size=(stream.int_in_range(1, 9), stream.int_in_range(1, 9)))
                        rs.apply(dm, layer, seed=seed)
                    except EXPECTED_EXCEPTIONS:
                        pass
            except EXPECTED_EXCEPTIONS:
                pass
    except EXPECTED_EXCEPTIONS:
        pass
    try:
        for name in list(proj.level_names)[:3]:
            try:
                proj.level(name)
            except EXPECTED_EXCEPTIONS:
                pass
    except EXPECTED_EXCEPTIONS:
        pass


def exercise_voxels(stream, g):
    """Everything that indexes the voxel buffer by the loaded dimensions (#722)."""
    w, h, d = g.size
    total = w * h * d
    _require(1 <= w <= 16384 and 1 <= h <= 16384 and 1 <= d <= 16384 and total <= 2 ** 28,
             "a grid outside the size limits loaded: %r" % (g.size,))
    blob = g.to_bytes()
    corners = [(x, y, z) for x in (0, w - 1) for y in (0, h - 1) for z in (0, d - 1)]
    for x, y, z in corners:
        v = g.get(x, y, z)
        g.set(x, y, z, v)
    _require(g.to_bytes() == blob, "get/set of the same values changed the grid")
    for x, y, z in ((w, 0, 0), (0, h, 0), (0, 0, d), (-1, 0, 0), (2 ** 31 - 1, 2 ** 31 - 1, 2 ** 31 - 1)):
        _require(g.get(x, y, z) == 0, "out-of-bounds get is not air")
    again = mcrfpy.VoxelGrid((1, 1, 1))
    again.from_bytes(blob)
    _require(again.to_bytes() == blob, "to_bytes() does not round-trip")
    _require(g.count_non_air() + g.count_material(0) == total, "voxel counts do not add up to the size")
    _read_seq(g, ("cell_size", "material_count", "width", "height", "depth"))
    for i in range(0, min(g.material_count, 4) + 2):
        g.get_material(i)
    for _ in range(4):
        try:
            g.project_column(stream.int_in_range(-1, w), stream.int_in_range(-1, d),
                             headroom=stream.int_in_range(0, 4))
        except EXPECTED_EXCEPTIONS:
            pass
    # Meshing and bulk edits cost time and memory in proportion to the grid: small grids only.
    if total > 32768:
        return
    for greedy in (False, True):
        g.greedy_meshing = greedy
        g.rebuild_mesh()
        _require(g.vertex_count % 6 == 0, "mesh vertex count is not whole quads")
    big = 2 ** 31 - 1
    picks = (-big - 1, -1, 0, 1, w - 1, w, big)
    for _ in range(stream.int_in_range(0, 6)):
        a = tuple(stream.pick_one(picks) for _ in range(3))
        b = tuple(stream.pick_one(picks) for _ in range(3))
        op = stream.int_in_range(0, 5)
        try:
            if op == 0:
                g.fill_box(a, b, stream.u8())
            elif op == 1:
                g.fill_box_hollow(a, b, stream.u8(), thickness=stream.pick_one((1, 2, big)))
            elif op == 2:
                g.fill_sphere(a, stream.pick_one((0, 1, 3, big)), stream.u8())
            elif op == 3:
                g.fill_cylinder(a, stream.pick_one((0, 1, 3, big)), stream.pick_one((1, 3, big)), stream.u8())
            elif op == 4:
                g.paste_region(g.copy_region(a, b), tuple(stream.pick_one(picks) for _ in range(3)),
                               skip_air=stream.bool())
            else:
                g.fill_noise(a, b, stream.u8(), threshold=stream.float_in_range(-1, 2),
                             scale=stream.pick_one((0.0, 0.1, 7.5, 65536.0, 1e30, float("inf"), float("nan"))),
                             seed=stream.u32())
        except EXPECTED_EXCEPTIONS:
            pass
    g.rebuild_mesh()
    _require(g.count_non_air() + g.count_material(0) == total, "voxel counts changed size after edits")


EXERCISE = {
    "mcvg": exercise_voxels,
    "tsx": exercise_tileset,
    "tsj": exercise_tileset,
    "tmx": exercise_tilemap,
    "tmj": exercise_tilemap,
    "json": exercise_tilemap,
    "ldtk": exercise_ldtk,
}


def fuzz_one_input(data):
    stream = ByteStream(data)
    if stream.remaining < 1:
        return
    ext, loader = LOADERS[stream.u8() % len(LOADERS)]
    body = stream.take(stream.remaining)
    _prepare_dir()
    path = "%s.%s" % (_TMP_BASE, ext)
    try:
        with open(path, "wb") as fh:
            fh.write(body)
    except OSError:
        return
    # The whole input is the file, so the choices made while exercising the loaded object
    # come from a stream derived from it (deterministic per input).
    stream = ByteStream(zlib.crc32(body).to_bytes(4, "little") * 64 + body[::-1])
    try:
        obj = loader(path)
        EXERCISE[ext](stream, obj)
    except PARSER_EXPECTED:
        pass
    finally:
        try:
            os.unlink(path)
        except OSError:
            pass
