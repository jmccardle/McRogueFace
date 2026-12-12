"""#723: a Tiled tile layer whose tile count is not width x height must not load.

Before the fix the loader appended whatever tiles the file had and
`TileMapFile.apply_to_tile_layer()` read `global_gids[y * w + x]` for every cell: a 64x64
layer with one CSV value read ~16 KB past a 4-byte buffer into the game's TileLayer.

Every crafted file here must be refused by `TileMapFile(path)` / `TileSetFile(path)` with
an OSError naming the file and the problem. If one loads anyway (unfixed engine), the test
goes on to call the consumer so that an ASan build reports the memory error, and fails.

Also covered, same loaders: both encodings the loader reads (TMX CSV, TMJ arrays), layers
with too many tiles, encodings it does not read (base64, XML <tile> children, infinite
maps: these used to load as empty layers), tile ids and attributes that are not numbers or
do not fit, tileset references (`firstgid`), tileset geometry, Wang ids, and files nested
deeply enough to overflow the stack.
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


tmp = tempfile.mkdtemp(prefix="issue723_")
counter = [0]

TSX = """<?xml version="1.0" encoding="UTF-8"?>
<tileset version="1.10" name="ts" tilewidth="16" tileheight="16" tilecount="16" columns="4"%s>
 <image source="ts.png" width="64" height="64"/>
%s</tileset>
"""


def write(name, text):
    path = os.path.join(tmp, name)
    with open(path, "w") as f:
        f.write(text)
    return path


write("ts.tsx", TSX % ("", ""))
write("ts2.tsx", TSX % ("", ""))


def tmx(width=2, height=2, data='<data encoding="csv">1,2,\n3,4</data>', tilesets=None,
        map_attrs="", extra=""):
    tilesets = tilesets if tilesets is not None else '<tileset firstgid="1" source="ts.tsx"/>'
    return f"""<?xml version="1.0" encoding="UTF-8"?>
<map version="1.10" orientation="orthogonal" width="{width}" height="{height}" tilewidth="16" tileheight="16"{map_attrs}>
 {tilesets}
 <layer id="1" name="Ground" width="{width}" height="{height}">
  {data}
 </layer>
 {extra}
</map>
"""


def tmj(width=2, height=2, data=(1, 2, 3, 4), tilesets=None, layer_extra=None, extra_layers=(),
        map_extra=None):
    layer = {"name": "Ground", "type": "tilelayer", "width": width, "height": height,
             "visible": True, "opacity": 1, "data": list(data) if data is not None else None}
    if data is None:
        del layer["data"]
    layer.update(layer_extra or {})
    doc = {"width": width, "height": height, "tilewidth": 16, "tileheight": 16,
           "orientation": "orthogonal",
           "tilesets": tilesets if tilesets is not None else [{"firstgid": 1, "source": "ts.tsx"}],
           "layers": [layer] + list(extra_layers)}
    doc.update(map_extra or {})
    return json.dumps(doc)


def apply_ground(tm, size=(64, 64)):
    layer = mcrfpy.TileLayer(name="ground", grid_size=size)
    tm.apply_to_tile_layer(layer, "Ground")
    print(f"    applied; last cell = {layer.at(size[0] - 1, size[1] - 1)}", flush=True)


def read_objects(tm):
    print(f"    objects: {type(tm.object_layer('Objs'))}", flush=True)


def expect_rejected(label, ext, text, needle, after_load=apply_ground, loader=None):
    counter[0] += 1
    path = write(f"case{counter[0]}.{ext}", text)
    loader = loader or mcrfpy.TileMapFile
    try:
        obj = loader(path)
    except OSError as e:
        msg = str(e)
        check(os.path.basename(path) in msg, f"{label}: error names the file")
        check(needle in msg, f"{label}: error says {needle!r} (got: {msg})")
        return
    except Exception as e:
        check(False, f"{label}: raised {type(e).__name__}, expected OSError: {e}")
        return
    print(f"  {label}: loaded (unfixed engine?); exercising the consumer", flush=True)
    if after_load:
        try:
            after_load(obj)
        except Exception as e:
            print(f"    consumer raised {type(e).__name__}: {e}")
    check(False, f"{label}: the file loaded; it must be rejected")


print("control: well-formed maps load and apply")
FLIP_H = 0x80000000
for ext, text in (("tmx", tmx(data=f'<data encoding="csv">1,{FLIP_H | 2},\n0,16</data>')),
                  ("tmj", tmj(data=(1, FLIP_H | 2, 0, 16)))):
    tm = mcrfpy.TileMapFile(write(f"control.{ext}", text))
    check(tm.tile_layer_data("Ground") == [1, FLIP_H | 2, 0, 16], f"control .{ext}: gids")
    layer = mcrfpy.TileLayer(name="ground", grid_size=(2, 2))
    tm.apply_to_tile_layer(layer, "Ground")
    cells = [layer.at(0, 0), layer.at(1, 0), layer.at(0, 1), layer.at(1, 1)]
    check(cells == [0, 1, -1, 15], f"control .{ext}: cells {cells} (flip bit stripped, 0 = empty)")
    # A target larger or smaller than the map only gets the overlap.
    small = mcrfpy.TileLayer(name="s", grid_size=(1, 1))
    tm.apply_to_tile_layer(small, "Ground")
    check(small.at(0, 0) == 0, f"control .{ext}: smaller target")
    check(tm.resolve_gid(16) == (0, 15) and tm.resolve_gid(0) == (-1, -1), f"control .{ext}: resolve_gid")
two = mcrfpy.TileMapFile(write("two.tmx", tmx(
    tilesets='<tileset firstgid="1" source="ts.tsx"/><tileset firstgid="17" source="ts2.tsx"/>',
    data='<data encoding="csv">1,16,17,18</data>')))
check(two.resolve_gid(18) == (1, 1) and two.resolve_gid(16) == (0, 15), "control: two tilesets, ascending firstgid")
empty = mcrfpy.TileMapFile(write("objects_only.tmj", json.dumps({
    "width": 2, "height": 2, "tilewidth": 16, "tileheight": 16, "tilesets": [],
    "layers": [{"name": "Objs", "type": "objectgroup", "objects": [{"id": 1, "x": 1.5, "y": 2}]}]})))
check(empty.object_layer("Objs") == [{"id": 1, "x": 1.5, "y": 2}], "control: object layer")

print("fewer tiles than width x height (the reported over-read)")
expect_rejected("64x64 TMX, CSV '1' (advisory PoC)", "tmx",
                tmx(64, 64, '<data encoding="csv">1</data>'), "tiles")
expect_rejected("64x64 TMJ, data [1]", "tmj", tmj(64, 64, (1,)), "tiles")
expect_rejected("64x64 TMX, empty CSV", "tmx", tmx(64, 64, '<data encoding="csv"></data>'), "tiles")
expect_rejected("64x64 TMX, no <data>", "tmx", tmx(64, 64, ""), "data")
expect_rejected("64x64 TMJ, no data", "tmj", tmj(64, 64, None), "data")
expect_rejected("65536x65536 TMJ, no tiles (width * height wraps a 32-bit int to 0)", "tmj",
                tmj(65536, 65536, ()), "tiles")

print("more tiles than width x height")
expect_rejected("2x2 TMX with 5 tiles", "tmx", tmx(data='<data encoding="csv">1,2,3,4,5</data>'), "tiles",
                after_load=lambda tm: apply_ground(tm, (2, 2)))
expect_rejected("2x2 TMJ with 5 tiles", "tmj", tmj(data=(1, 2, 3, 4, 5)), "tiles",
                after_load=lambda tm: apply_ground(tm, (2, 2)))
expect_rejected("layer size negative", "tmj", tmj(-2, -2, (1, 2, 3, 4)), "size")

print("encodings the loader does not read (they loaded as empty layers)")
expect_rejected("TMJ base64 data", "tmj", tmj(layer_extra={"data": "AQAAAAIAAAADAAAABAAAAA==", "encoding": "base64"}),
                "encoding")
expect_rejected("TMX base64 data", "tmx", tmx(data='<data encoding="base64">AQAAAAIAAAADAAAABAAAAA==</data>'),
                "encoding")
expect_rejected("TMX <tile> children", "tmx",
                tmx(data='<data><tile gid="1"/><tile gid="2"/><tile gid="3"/><tile gid="4"/></data>'), "encoding")
expect_rejected("TMX infinite map", "tmx",
                tmx(map_attrs=' infinite="1"',
                    data='<data encoding="csv"><chunk x="0" y="0" width="2" height="2">1,2,3,4</chunk></data>'),
                "infinite")
expect_rejected("TMJ infinite map", "tmj",
                tmj(data=None, map_extra={"infinite": True},
                    layer_extra={"chunks": [{"x": 0, "y": 0, "width": 2, "height": 2, "data": [1, 2, 3, 4]}]}),
                "infinite")

print("tile ids")
for bad in ("1,2,3,4x", "1,2,3,-1", "1,2,3,4294967296", "1,2,3,0x10", "1,2,3,1e3", "1,2,,4,5"):
    expect_rejected(f"TMX CSV {bad!r}", "tmx", tmx(data=f'<data encoding="csv">{bad}</data>'),
                    "tile", after_load=lambda tm: apply_ground(tm, (2, 2)))
for bad in (-1, 2 ** 32, 1.5, "7", None, [1]):
    expect_rejected(f"TMJ tile {bad!r}", "tmj", tmj(data=(1, 2, 3, bad)), "tile",
                    after_load=lambda tm: apply_ground(tm, (2, 2)))

print("attributes that are not numbers or do not fit")
expect_rejected("TMX width '2abc'", "tmx", tmx().replace('<layer id="1" name="Ground" width="2"',
                                                          '<layer id="1" name="Ground" width="2abc"'), "width")
expect_rejected("TMX width 2**40", "tmx", tmx(width=2 ** 40), "width")
expect_rejected("TMJ width 1e300", "tmj", tmj().replace('"width": 2', '"width": 1e300'), "width")
expect_rejected("TMJ width 'wide'", "tmj", tmj().replace('"width": 2', '"width": "wide"'), "width")

print("tileset references")
expect_rejected("firstgid 0", "tmx", tmx(tilesets='<tileset firstgid="0" source="ts.tsx"/>'), "firstgid")
expect_rejected("firstgid -5", "tmj", tmj(tilesets=[{"firstgid": -5, "source": "ts.tsx"}]), "firstgid")
expect_rejected("firstgid descending", "tmx",
                tmx(tilesets='<tileset firstgid="17" source="ts.tsx"/><tileset firstgid="1" source="ts2.tsx"/>'),
                "firstgid")
expect_rejected("firstgid repeated", "tmj",
                tmj(tilesets=[{"firstgid": 1, "source": "ts.tsx"}, {"firstgid": 1, "source": "ts2.tsx"}]),
                "firstgid")
expect_rejected("embedded tileset", "tmx",
                tmx(tilesets='<tileset firstgid="1" name="e" tilewidth="16" tileheight="16" tilecount="4" columns="2"/>'),
                "embedded")
expect_rejected("tileset file missing", "tmx", tmx(tilesets='<tileset firstgid="1" source="nope.tsx"/>'),
                "nope.tsx")
write("bad_ts.tsx", TSX.replace('tilewidth="16"', 'tilewidth="-16"') % ("", ""))
expect_rejected("map naming a bad tileset: both files named", "tmx",
                tmx(tilesets='<tileset firstgid="1" source="bad_ts.tsx"/>'), "bad_ts.tsx")

print("tileset files")
TS = mcrfpy.TileSetFile
expect_rejected("tsx tilewidth -16", "tsx", TSX.replace('tilewidth="16"', 'tilewidth="-16"') % ("", ""),
                "tilewidth", after_load=None, loader=TS)
expect_rejected("tsx tilecount junk", "tsx", TSX.replace('tilecount="16"', 'tilecount="lots"') % ("", ""),
                "tilecount", after_load=None, loader=TS)
expect_rejected("tsx columns -4", "tsx", TSX.replace('columns="4"', 'columns="-4"') % ("", ""),
                "columns", after_load=None, loader=TS)
expect_rejected("tsj tilecount -1", "tsj", json.dumps({"name": "t", "tilewidth": 16, "tileheight": 16,
                                                         "tilecount": -1, "columns": 4, "image": "ts.png"}),
                "tilecount", after_load=None, loader=TS)
WANG = ' <wangsets><wangset name="w" type="corner" tile="-1"><wangcolor name="a" color="#ff0000" tile="-1" probability="1"/>%s</wangset></wangsets>\n'
for label, wid in (("9 values", "0,1,0,1,0,1,0,1,0"), ("7 values", "0,1,0,1,0,1,0"),
                   ("value 256 (would alias colour 0)", "0,256,0,1,0,1,0,1"),
                   ("negative value", "0,-1,0,1,0,1,0,1"), ("old hex form", "0x1010101")):
    expect_rejected(f"tsx wangid: {label}", "tsx",
                    TSX % ("", WANG % f'<wangtile tileid="0" wangid="{wid}"/>'),
                    "wangid", after_load=None, loader=TS)
expect_rejected("tsx wangtile tileid -3", "tsx",
                TSX % ("", WANG % '<wangtile tileid="-3" wangid="0,1,0,1,0,1,0,1"/>'),
                "tileid", after_load=None, loader=TS)
expect_rejected("tsj wangid value 300", "tsj", json.dumps({
    "name": "t", "tilewidth": 16, "tileheight": 16, "tilecount": 16, "columns": 4, "image": "ts.png",
    "wangsets": [{"name": "w", "type": "corner", "colors": [{"name": "a", "tile": -1}],
                  "wangtiles": [{"tileid": 0, "wangid": [0, 300, 0, 1, 0, 1, 0, 1]}]}]}),
    "wangid", after_load=None, loader=TS)
ok_wang = TS(write("wang_ok.tsx", TSX % ("", WANG % '<wangtile tileid="5" wangid="0,1,0,1,0,1,0,1"/>')))
res = ok_wang.wang_set("w").resolve(mcrfpy.DiscreteMap((2, 2), fill=1))
check(res == [5, 5, 5, 5], f"control: wang set resolves ({res})")

print("nesting depth (stack overflow in the parser / JSON conversion)")
DEPTH = 200000
expect_rejected("TMX elements nested 200000 deep", "tmx",
                tmx(extra="<a>" * DEPTH + "</a>" * DEPTH), "nested", after_load=None)
expect_rejected("TSX elements nested 200000 deep", "tsx",
                TSX % ("", "<a>" * DEPTH + "</a>" * DEPTH), "nested", after_load=None, loader=TS)
expect_rejected("TMJ objects nested 200000 deep", "tmj",
                tmj(extra_layers=[{"name": "Objs", "type": "objectgroup", "objects": "@@"}]).replace(
                    '"@@"', "[" * DEPTH + "]" * DEPTH),
                "nested", after_load=read_objects)
# A DOCTYPE hid nesting from the depth check: RapidXML skips a DOCTYPE's whole [ ... ] internal
# subset (ignoring '>' inside it) and accepts one inside element content, so closing tags placed
# in the subset lowered the checker's count but never reached the parser (stack overflow in
# parse_node_contents, ~1.7 MB of input). Tiled never writes a DOCTYPE: any is refused.
BYPASS = ("<a>" * 120 + "<!DOCTYPE x [>" + "</a>" * 120 + "]>") * 2000
expect_rejected("TMX depth hidden by DOCTYPE subsets", "tmx", tmx(extra=BYPASS), "DOCTYPE", after_load=None)
expect_rejected("TSX depth hidden by DOCTYPE subsets", "tsx", TSX % ("", BYPASS), "DOCTYPE",
                after_load=None, loader=TS)
expect_rejected("TMX with an ordinary DOCTYPE", "tmx", tmx(extra="<!DOCTYPE map>"), "DOCTYPE", after_load=None)
expect_rejected("TMX with a lowercase doctype", "tmx", tmx(extra="<!doctype map>"), "DOCTYPE", after_load=None)
expect_rejected("TMX with a DOCTYPE before the root", "tmx",
                "<!DOCTYPE map [<!ENTITY a 'b'>]>\n" + tmx(), "DOCTYPE", after_load=None)
doc_in_comment = mcrfpy.TileMapFile(write("doctype_comment.tmx", tmx(extra="<!-- <!DOCTYPE x [ --><![CDATA[<!DOCTYPE y>]]>")))
check(doc_in_comment.tile_layer_data("Ground") == [1, 2, 3, 4], "control: DOCTYPE text inside a comment or CDATA is not a DOCTYPE")

# Depth is counted on elements only: comments, CDATA and quoted '<' do not nest.
quiet = mcrfpy.TileMapFile(write("quiet.tmx", tmx(
    extra="<!-- " + "<a>" * 500 + " -->" + '<properties><property name="p" value="' + "&lt;a>" * 500 + '"/></properties>')))
check(quiet.tile_layer_data("Ground") == [1, 2, 3, 4], "control: 500 '<a>' in a comment and in an attribute are not depth")

print("tracked fixtures still load")
assets = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "tiled")
for name in ("test_map.tmx", "test_map.tmj"):
    tm = mcrfpy.TileMapFile(os.path.join(assets, name))
    n = sum(len(tm.tile_layer_data(layer)) for layer in tm.tile_layer_names)
    check(n == tm.width * tm.height * len(tm.tile_layer_names), f"{name}: {n} tiles")
for name in ("test_tileset.tsx", "test_tileset.tsj"):
    ts = TS(os.path.join(assets, name))
    check(ts.tile_count > 0, f"{name}: {ts.tile_count} tiles")

shutil.rmtree(tmp, ignore_errors=True)
if failures:
    print(f"FAIL: {len(failures)} check(s)")
    for f in failures:
        print(f"  - {f}")
    sys.exit(1)
print("PASS")
sys.exit(0)
