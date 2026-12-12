"""#721: an .ldtk auto-rule whose `size` does not match its `pattern` must not load.

Before the fix `parseAutoRule` took `size` and `pattern` as the file gave them, and
`AutoRuleSet.resolve()` / `apply()` indexed `size * size` pattern cells: a heap overflow
WRITE in flipPatternX / flipPatternY (the file chooses the distance and, with flipY, the
values) and a READ in matchPattern.

Every crafted project here must be refused by `LdtkProject(path)` with an OSError that
names the file and the problem. If one loads anyway (unfixed engine), the test goes on to
call resolve() so that an ASan build reports the memory error itself, and fails.

Also covered, same loader: precomputed tiles without a position (their coordinates were
read uninitialised), an IntGrid layer whose cell count is not width x height, numbers that
do not fit an int, and JSON nested deeply enough to overflow the stack.
"""
import json
import os
import shutil
import sys
import tempfile

import mcrfpy

failures = []


def check(cond, label):
    if cond:
        print(f"  ok: {label}")
    else:
        print(f"  FAIL: {label}")
        failures.append(label)


def project(rules=None, levels=None, enums=None, layer_extra=None):
    layer = {
        "type": "IntGrid", "identifier": "Walls", "uid": 1, "gridSize": 16,
        "intGridValues": [{"value": 1, "identifier": "wall"}],
        "autoRuleGroups": [{"name": "g", "active": True, "rules": rules or []}],
    }
    layer.update(layer_extra or {})
    return {
        "jsonVersion": "1.5.3",
        "defs": {"tilesets": [], "enums": enums if enums is not None else [], "layers": [layer]},
        "levels": levels or [],
    }


def rule(size, pattern, **kw):
    r = {"uid": 10, "active": True, "size": size, "pattern": pattern, "tileRectsIds": [[0]]}
    r.update(kw)
    return r


def level(**layer_kw):
    layer = {"__identifier": "Walls", "__type": "IntGrid", "__cWid": 2, "__cHei": 2,
             "__gridSize": 16, "intGridCsv": [1, 1, 1, 1], "autoLayerTiles": [],
             "gridTiles": [], "entityInstances": []}
    layer.update(layer_kw)
    return [{"identifier": "L0", "pxWid": 32, "pxHei": 32, "worldX": 0, "worldY": 0,
             "layerInstances": [layer]}]


tmp = tempfile.mkdtemp(prefix="issue721_")
counter = [0]


def write(doc, text=None):
    counter[0] += 1
    path = os.path.join(tmp, f"case{counter[0]}.ldtk")
    with open(path, "w") as f:
        f.write(text if text is not None else json.dumps(doc))
    return path


def expect_rejected(label, doc, needle, text=None, after_load=None):
    """LdtkProject(path) must raise OSError naming the file and `needle`."""
    path = write(doc, text)
    try:
        proj = mcrfpy.LdtkProject(path)
    except OSError as e:
        msg = str(e)
        check(os.path.basename(path) in msg, f"{label}: error names the file")
        check(needle in msg, f"{label}: error says {needle!r} (got: {msg})")
        return
    except Exception as e:  # wrong type is a failure, not a crash
        check(False, f"{label}: raised {type(e).__name__}, expected OSError: {e}")
        return
    print(f"  {label}: loaded (unfixed engine?); exercising the consumer", flush=True)
    if after_load:
        after_load(proj)
    check(False, f"{label}: the project loaded; it must be rejected")


def resolve_walls(proj):
    out = proj.ruleset("Walls").resolve(mcrfpy.DiscreteMap((4, 4), fill=1))
    print(f"    resolve returned {len(out)} cells", flush=True)


def apply_walls(proj):
    layer = mcrfpy.TileLayer(name="t", grid_size=(4, 4))
    proj.ruleset("Walls").apply(mcrfpy.DiscreteMap((4, 4), fill=1), layer)


def read_level(proj):
    print(f"    level: {proj.level('L0')['layers'][0]['auto_tiles'][:1]}", flush=True)


print("control: well-formed rules load and resolve")
ctl = write(project(rules=[
    rule(3, [0, 0, 0, 0, 1, 0, 0, 0, 0], uid=1, flipX=True, flipY=True, breakOnMatch=False),
    # An asymmetric 3x3 pattern (not-wall above, wall below): its flipY is a different pattern.
    rule(3, [0, -1, 0, 0, 1, 0, 0, 1, 0], uid=3, tileRectsIds=[[9]], flipY=True),
    rule(1, [1], uid=2, tileRectsIds=[[7]]),
], levels=level(autoLayerTiles=[{"px": [16, 16], "src": [0, 0], "f": 0, "t": 3, "a": 1}])))
proj = mcrfpy.LdtkProject(ctl)
rs = proj.ruleset("Walls")
check(rs.rule_count == 3, "control: 3 rules")
out = rs.resolve(mcrfpy.DiscreteMap((4, 4), fill=1))
check(len(out) == 16 and all(t in (7, 9) for t in out), f"control: every cell resolved ({out})")
check(out[0:4] == [9] * 4 and out[4:12] == [7] * 8 and out[12:16] == [9] * 4,
      "control: top row matches the asymmetric rule, bottom row its flipY, the rest the 1x1 rule")
layer = mcrfpy.TileLayer(name="t", grid_size=(4, 4))
rs.apply(mcrfpy.DiscreteMap((4, 4), fill=1), layer)
check(layer.at(1, 1) == 7, "control: apply() writes the resolved tile")
lv = proj.level("L0")["layers"][0]
check(lv["auto_tiles"] == [{"tile_id": 3, "x": 1, "y": 1, "flip": 0, "alpha": 1.0}],
      f"control: precomputed tile position ({lv['auto_tiles']})")
check(lv["intgrid"] == [1, 1, 1, 1], "control: intgrid")

print("size / pattern mismatch (the reported overflow)")
expect_rejected("size 11, 1 value, flipX (advisory PoC)",
                project(rules=[rule(11, [1], flipX=True)]), "pattern", after_load=resolve_walls)
expect_rejected("size 11, 11 values, flipY (advisory PoC: chosen values written)",
                project(rules=[rule(11, [7] * 11, flipY=True)]), "pattern", after_load=resolve_walls)
expect_rejected("size 3, 8 values, no flip (read past the end)",
                project(rules=[rule(3, [1] * 8)]), "pattern", after_load=resolve_walls)
expect_rejected("size 3, 8 values, via apply()",
                project(rules=[rule(3, [1] * 8, flipX=True, flipY=True)]), "pattern", after_load=apply_walls)
expect_rejected("size 3, 10 values (too many)",
                project(rules=[rule(3, [1] * 10)]), "pattern", after_load=resolve_walls)
expect_rejected("size 5, pattern missing",
                project(rules=[{"uid": 1, "size": 5, "tileRectsIds": [[0]]}]), "pattern",
                after_load=resolve_walls)
expect_rejected("size 3, pattern not an array",
                project(rules=[rule(3, "111111111")]), "pattern", after_load=resolve_walls)

print("size itself")
expect_rejected("size 0", project(rules=[rule(0, [])]), "size", after_load=resolve_walls)
expect_rejected("size -3", project(rules=[rule(-3, [1] * 9, flipX=True)]), "size", after_load=resolve_walls)
expect_rejected("size 2 (even)", project(rules=[rule(2, [1] * 4)]), "size", after_load=resolve_walls)
expect_rejected("size 65537 (size * size wraps a 32-bit int to 131073... not to the pattern)",
                project(rules=[rule(65537, [1], flipX=True)]), "size", after_load=resolve_walls)
expect_rejected("size 2**40", project(rules=[rule(2 ** 40, [1])]), "size", after_load=resolve_walls)
expect_rejected("size 1e300", None, "size",
                text=json.dumps(project(rules=[rule(3, [1] * 9)])).replace('"size": 3', '"size": 1e300'),
                after_load=resolve_walls)
expect_rejected("size 'three'", project(rules=[rule("three", [1] * 9)]), "size", after_load=resolve_walls)

print("other values the resolver trusts")
expect_rejected("negative tile id", project(rules=[rule(1, [1], tileRectsIds=[[-5]])]), "tile",
                after_load=resolve_walls)
expect_rejected("pattern value 2**40", project(rules=[rule(1, [2 ** 40])]), "pattern",
                after_load=resolve_walls)

print("level data")
expect_rejected("precomputed tile without px (coordinates were uninitialised)",
                project(levels=level(autoLayerTiles=[{"src": [0, 0], "f": 0, "t": 0, "a": 1}])),
                "px", after_load=read_level)
expect_rejected("grid tile without px",
                project(levels=level(gridTiles=[{"t": 4}])), "px", after_load=read_level)
expect_rejected("tiles in a layer with gridSize 0",
                project(levels=level(__gridSize=0, autoLayerTiles=[{"px": [0, 0], "t": 0}])),
                "gridSize", after_load=read_level)
expect_rejected("intGridCsv shorter than width x height",
                project(levels=level(__cWid=64, __cHei=64, intGridCsv=[1])), "intGridCsv")
expect_rejected("intGridCsv longer than width x height",
                project(levels=level(intGridCsv=[1] * 5)), "intGridCsv")
expect_rejected("negative layer size",
                project(levels=level(__cWid=-2, __cHei=-2)), "size")

print("nesting depth (stack overflow in the JSON copy / conversion)")
deep = "[" * 200000 + "]" * 200000
doc_text = json.dumps(project(rules=[rule(1, [1])])).replace('"enums": []', '"enums": ' + deep)


def read_enums(proj):
    print(f"    enums: {type(proj.enums)}", flush=True)


expect_rejected("enums nested 200000 deep", None, "nested", text=doc_text, after_load=read_enums)

print("tracked fixture still loads")
fixture = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "fixtures", "test_project.ldtk")
fx = mcrfpy.LdtkProject(fixture)
check(fx.ruleset("Terrain").rule_count == 3, "tests/fixtures/test_project.ldtk: 3 rules")

shutil.rmtree(tmp, ignore_errors=True)
if failures:
    print(f"FAIL: {len(failures)} check(s)")
    for f in failures:
        print(f"  - {f}")
    sys.exit(1)
print("PASS")
sys.exit(0)
