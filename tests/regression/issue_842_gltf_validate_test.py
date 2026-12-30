"""#842: a corrupt glTF file is refused with an error; the loader never reads out of bounds.

Each case is one of the engine's sample models with one thing broken. A case passes only on the
expected exception, naming the file and what is wrong: a crash or a silent load fails it. Whether
anything was read out of bounds on the way is for the AddressSanitizer run (`make asan-test`).

The second half is the other side: files that break a rule of the format but are safe to read,
and valid files of a kind the check could get wrong, still load.
"""
import base64
import copy
import os
import struct
import sys
import tempfile

import mcrfpy

from _glb_edit import read_glb, write_glb

fails = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        fails.append(msg)


MODELS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "assets", "models")
CRYSTAL = read_glb(os.path.join(MODELS, "crystal.glb"))   # static: POSITION NORMAL UV COLOR, indices
SPROUT = read_glb(os.path.join(MODELS, "sprout.glb"))     # skinned, two clips
_tmp = tempfile.TemporaryDirectory(prefix="mcrf842_")
_n = [0]
FLOAT, UBYTE, USHORT, UINT = 5126, 5121, 5123, 5125
U32 = 2 ** 32


def build(edit, base=CRYSTAL, with_bin=True):
    """`base` with edit(doc, blob) applied, written to a new file."""
    doc, blob = copy.deepcopy(base[0]), bytearray(base[1])
    edit(doc, blob)
    if doc["buffers"] and "uri" not in doc["buffers"][0]:
        doc["buffers"][0].setdefault("byteLength", len(blob))
    _n[0] += 1
    return write_glb(os.path.join(_tmp.name, "m%d.glb" % _n[0]), doc, blob if with_bin else None)


def refused(what, edit, *words, base=CRYSTAL, kind=ValueError, with_bin=True):
    path = build(edit, base, with_bin)
    try:
        model = mcrfpy.Model3D(path)
    except Exception as e:
        ok = type(e) is kind and path in str(e) and all(w in str(e) for w in words)
        check(ok, "%s: %s: %s" % (what, type(e).__name__, str(e).replace(path, "<file>")))
    else:
        check(False, "%s: loaded silently, %d vertices" % (what, model.vertex_count))


def loads(what, edit, base=CRYSTAL, vertices=None, bounds=None):
    path = build(edit, base)
    try:
        model = mcrfpy.Model3D(path)
    except Exception as e:
        check(False, "%s: %s: %s" % (what, type(e).__name__, e))
        return
    ok = vertices is None or model.vertex_count == vertices
    got = [c for p in model.bounds for c in p]
    if bounds is not None:
        ok = ok and all(abs(a - b) < 1e-5 for a, b in zip(got, [c for p in bounds for c in p]))
    check(ok, "%s: still loads (%d vertices, bounds %s)" % (what, model.vertex_count, model.bounds))


def add(doc, blob, data, view=None, **accessor):
    """Append `data` as a new bufferView; with accessor fields, an accessor on it. The index."""
    blob.extend(b"\0" * (-len(blob) % 4))
    doc["bufferViews"].append(dict({"buffer": 0, "byteOffset": len(blob),
                                    "byteLength": len(data)}, **(view or {})))
    blob.extend(data)
    doc["buffers"][0]["byteLength"] = len(blob)
    if not accessor:
        return len(doc["bufferViews"]) - 1
    accessor["bufferView"] = len(doc["bufferViews"]) - 1
    doc["accessors"].append(accessor)
    return len(doc["accessors"]) - 1


def put(section, index, **values):
    """An edit that sets keys of doc[section][index]; None removes the key."""
    def edit(doc, blob):
        for key, value in values.items():
            if value is None:
                doc[section][index].pop(key, None)
            else:
                doc[section][index][key] = value
    return edit


def all_vertex_counts(count, **more):
    def edit(doc, blob):
        for a in range(4):
            doc["accessors"][a].update(count=count, **more)
    return edit


def prim(doc):
    return doc["meshes"][0]["primitives"][0]


# --- accessor bounds ---------------------------------------------------------------------------
refused("the issue's file: 2,000 more vertices than the buffer holds", all_vertex_counts(2060),
        "POSITION", "accessor 0", "bufferView 0")
refused("30 million more", all_vertex_counts(30_000_060), "POSITION", "accessor 0")
refused("one vertex more than its bufferView holds", put("accessors", 3, count=61),
        "primitive 0 of mesh 0", "COLOR_0", "accessor 3", "bufferView 3")
refused("one index more", put("accessors", 4, count=73), "indices", "accessor 4", "bufferView 4")
refused("an accessor offset past its view", put("accessors", 1, byteOffset=12),
        "NORMAL", "accessor 1")
refused("a component type wider than the data", put("accessors", 3, componentType=FLOAT),
        "COLOR_0", "accessor 3")
refused("indices read as 32-bit over 8-bit data", put("accessors", 4, componentType=UINT),
        "indices", "accessor 4")
refused("a stride that runs past the view", put("bufferViews", 0, byteStride=16),
        "POSITION", "accessor 0")

# --- integer overflow ----------------------------------------------------------------------------
refused("stride * (count - 1) wraps to 0", lambda d, b: (
    put("bufferViews", 0, byteStride=2 ** 61)(d, b), all_vertex_counts(9)(d, b)),
        "POSITION", "accessor 0")
refused("offset + size wraps", put("accessors", 0, byteOffset=2 ** 63 - 1), "accessor 0")
refused("a view's offset + length wraps", put("bufferViews", 0, byteOffset=2 ** 63 - 1,
                                              byteLength=2 ** 63 - 1), "accessor 0", "bufferView 0")
refused("the greatest count", put("accessors", 0, count=2 ** 63 - 1), "accessor 0")

# --- buffer views and buffers -----------------------------------------------------------------------
refused("a bufferView longer than its buffer", put("bufferViews", 4, byteLength=100000),
        "indices", "accessor 4", "bufferView 4", "buffer 0")
refused("a bufferView starting past its buffer", put("bufferViews", 0, byteOffset=100000),
        "POSITION", "bufferView 0", "buffer 0")
refused("a .glb with no binary chunk", lambda d, b: None, "POSITION", "buffer 0", "no data",
        with_bin=False)


def second_buffer(doc, blob):
    doc["buffers"].append({"byteLength": 4096})
    doc["bufferViews"][1]["buffer"] = 1


refused("a buffer with neither a uri nor data", second_buffer, "NORMAL", "buffer 1", "no data")
refused("a missing .bin", put("buffers", 0, uri="not_there.bin"), kind=RuntimeError)


def short_uri(doc, blob):
    doc["buffers"][0]["uri"] = ("data:application/octet-stream;base64,"
                                + base64.b64encode(blob[:600]).decode())


refused("a data: URI shorter than byteLength", short_uri, "buffer 0", "2232", "data: URI")


def bin_file(length):
    """The buffer in a .bin of its own (2232 bytes), with a byteLength of `length`."""
    def edit(doc, blob):
        with open(os.path.join(_tmp.name, "crystal.bin"), "wb") as f:
            f.write(blob)
        doc["buffers"][0].update(uri="crystal.bin", byteLength=length)
    return edit


# cgltf would allocate the byteLength before finding out (AddressSanitizer stops at that)
refused("a .bin shorter than byteLength", bin_file(2 ** 62), kind=RuntimeError)
refused("a data: URI with a huge byteLength", lambda d, b: (
    short_uri(d, b), d["buffers"][0].update(byteLength=2 ** 62)), "buffer 0", "data: URI")

# --- accessor types ----------------------------------------------------------------------------------
refused("a componentType glTF does not define", put("accessors", 0, componentType=5124),
        "accessor 0", "componentType")
refused("a missing type", put("accessors", 0, type=None), "accessor 0", "type")

# --- attributes that do not agree ---------------------------------------------------------------------
for name, index in (("NORMAL", 1), ("TEXCOORD_0", 2), ("COLOR_0", 3)):
    refused("fewer %s than POSITION" % name, put("accessors", index, count=59),
            name, "accessor %d" % index, "59", "60")
for name, index in (("JOINTS_0", 4), ("WEIGHTS_0", 5)):
    refused("fewer %s than POSITION" % name, put("accessors", index, count=1),
            name, "accessor %d" % index, base=SPROUT)

# --- index values -----------------------------------------------------------------------------------


def set_index(doc, blob):
    blob[doc["bufferViews"][4]["byteOffset"] + 7] = 60


refused("an index equal to the vertex count", set_index, "index 7", "vertex 60", "60 vertices")


def wide_index(doc, blob):
    prim(doc)["indices"] = add(doc, blob, struct.pack("<3I", 0, 1, U32 - 1),
                               componentType=UINT, count=3, type="SCALAR")


refused("a 32-bit index of 2**32 - 1", wide_index, "index 2", str(U32 - 1))

# --- sparse accessors --------------------------------------------------------------------------------
MOVED = (5.0, 6.0, 7.0)


def sparse(index=(3,), values=None, count=None, component=USHORT, base=True,
           offset=None, values_offset=None, accessor=0):
    """Accessor `accessor` made sparse: element index[i] is values[i]."""
    def edit(doc, blob):
        rows = values if values is not None else [MOVED] * len(index)
        fmt = {USHORT: "H", UBYTE: "B", UINT: "I"}.get(component, "H")
        i_view = add(doc, blob, struct.pack("<%d%s" % (len(index), fmt), *index))
        v_view = add(doc, blob, b"".join(struct.pack("<%df" % len(r), *r) for r in rows))
        a = doc["accessors"][accessor]
        a["sparse"] = {"count": len(index) if count is None else count,
                       "indices": {"bufferView": i_view, "componentType": component},
                       "values": {"bufferView": v_view}}
        if offset is not None:
            a["sparse"]["indices"]["byteOffset"] = offset
        if values_offset is not None:
            a["sparse"]["values"]["byteOffset"] = values_offset
        if not base:
            del a["bufferView"]
    return edit


refused("sparse: more entries than its views hold", sparse(count=40), "accessor 0", "sparse")
refused("sparse: more entries than the accessor", sparse(count=2 ** 62), "accessor 0", "sparse")
refused("sparse: the indices' offset past their view", sparse(offset=2 ** 63 - 1),
        "accessor 0", "sparse")
refused("sparse: the values' offset past their view", sparse(values_offset=4),
        "accessor 0", "sparse")
refused("sparse: values shorter than an element", sparse(values=[(1.0,)]), "accessor 0", "sparse")
refused("sparse: an undefined index component type", sparse(component=1), "accessor 0", "sparse")


def sparse_view_past_buffer(doc, blob):
    sparse()(doc, blob)
    doc["bufferViews"][doc["accessors"][0]["sparse"]["values"]["bufferView"]]["byteLength"] = 10 ** 6


refused("sparse: a values view past its buffer", sparse_view_past_buffer,
        "accessor 0", "sparse", "bufferView 6", "buffer 0")


def sparse_bad_index(doc, blob):
    prim(doc)["indices"] = 4
    i_view = add(doc, blob, struct.pack("<H", 5))
    v_view = add(doc, blob, bytes([200]))
    doc["accessors"][4]["sparse"] = {"count": 1, "values": {"bufferView": v_view},
                                     "indices": {"bufferView": i_view, "componentType": USHORT}}


refused("sparse indices naming a vertex that is not there", sparse_bad_index, "index 5", "vertex 200")

# --- allocations the file does not back --------------------------------------------------------------


def no_data(count):
    """Vertices with no bufferView: all zeros by the format, whatever their number."""
    def edit(doc, blob):
        prim(doc)["attributes"] = {"POSITION": 0}
        doc["accessors"][0].update(count=count)
        del doc["accessors"][0]["bufferView"]
    return edit


refused("a billion vertices and no data for them", no_data(10 ** 9), "POSITION", "accessor 0")


def one_too_many(doc, blob):
    """Two primitives of vertices with no data: either would do alone, not both."""
    no_data(2 ** 23)(doc, blob)
    doc["accessors"].append({"componentType": FLOAT, "type": "VEC3", "count": 3000})
    doc["meshes"][0]["primitives"] = [{"attributes": {"POSITION": 5}},
                                      {"attributes": {"POSITION": 0}}]


refused("primitives that add up to too many vertices with no data", one_too_many,
        "primitive 1", "POSITION")


def empty_indices(doc, blob):
    doc["accessors"][4].update(count=10 ** 9)
    del doc["accessors"][4]["bufferView"]


refused("a billion indices and no data for them", empty_indices, "indices", "accessor 4")

# --- skins and clips -----------------------------------------------------------------------------------
refused("inverse bind matrices past their view", put("accessors", 7, count=4),
        "inverseBindMatrices", "accessor 7", base=SPROUT)
refused("inverse bind matrices that are not MAT4", put("accessors", 7, type="VEC4"),
        "inverseBindMatrices", "accessor 7", "MAT4", base=SPROUT)


def long_clip(doc, blob):
    for a in (8, 9, 10):
        doc["accessors"][a]["count"] = 50


refused("a clip's keys past their view", long_clip, "clip 'idle'", "channel 0", "accessor 8",
        base=SPROUT)


def clip_values(doc, blob):
    doc["bufferViews"][9]["byteLength"] = 40


refused("a clip's values past their view", clip_values, "clip 'idle'", "channel 0", "accessor 9",
        base=SPROUT)


def clip_no_data(doc, blob):
    for a in (8, 9, 10):
        doc["accessors"][a]["count"] = 10 ** 9
        del doc["accessors"][a]["bufferView"]


refused("a clip of a billion keys with no data", clip_no_data, "clip 'idle'", "accessor 9",
        base=SPROUT)

# --- images -------------------------------------------------------------------------------------------


def image(**view):
    def edit(doc, blob):
        png = add(doc, blob, b"\x89PNG\r\n\x1a\n" + bytes(40), view)
        doc["images"] = [{"bufferView": png, "mimeType": "image/png"}]
        doc["textures"] = [{"source": 0}]
        doc["materials"] = [{"name": "skin", "pbrMetallicRoughness":
                             {"baseColorTexture": {"index": 0}}}]
        prim(doc)["material"] = 0
    return edit


refused("an embedded image past its buffer", image(byteLength=10 ** 8), "material 0 'skin'",
        "bufferView 5", "buffer 0")
refused("an embedded image whose offset wraps", image(byteOffset=2 ** 63 - 1), "material 0 'skin'",
        "bufferView 5")

# --- the more specific errors still win -----------------------------------------------------------------


def cycle(doc, blob):
    doc["nodes"][3]["children"] = [1]
    doc["scenes"][0]["nodes"] = [0]


refused("a node cycle above a joint (#801)", cycle, "node cycle", base=SPROUT)


def many_joints(doc, blob):
    doc["skins"][0]["joints"] = [1] * 200


refused("too many joints (#796)", many_joints, "at most 64", base=SPROUT)
refused("keys and values that disagree (#838)", put("accessors", 9, count=50),
        "50 values for 5 keys", base=SPROUT)

# ==========================================================================================
# Files that still load
# ==========================================================================================
BOUNDS = ((-0.375, 0.0, -0.32475951), (0.375, 1.25, 0.32475951))
loads("the sample model", lambda d, b: None, vertices=60, bounds=BOUNDS)


loads("the buffer in a .bin", bin_file(2232), vertices=60, bounds=BOUNDS)


def broken_unused(doc, blob):
    doc["accessors"].append({"bufferView": 0, "componentType": FLOAT, "type": "VEC4",
                             "count": 10 ** 9})
    prim(doc)["attributes"]["TANGENT"] = 5
    doc["meshes"][0]["primitives"].append({"attributes": {"POSITION": 5}, "mode": 1})


loads("a broken accessor nothing reads (TANGENT, a LINES primitive)", broken_unused, vertices=60)
loads("more normals than vertices", lambda d, b: d["accessors"][0].update(count=57) or
      d["accessors"][4].update(count=57), vertices=57)
loads("vertices with no data within reason (zeros, by the format)", no_data(1000), vertices=1000,
      bounds=((0, 0, 0), (0, 0, 0)))
loads("mesh weights without morph targets", lambda d, b: d["meshes"][0].update(weights=[0.5]),
      vertices=60)
loads("fewer inverse bind matrices than joints (#614)", put("accessors", 7, count=2), base=SPROUT,
      vertices=120)
loads("a view that ends exactly at its last element, with a stride", lambda d, b:
      d["accessors"][0].update(bufferView=add(
          d, b, b"".join(struct.pack("<4f", i, 1, 2, 9) for i in range(60))[:-4],
          {"byteStride": 16})), vertices=60, bounds=((0, 1, 2), (59, 1, 2)))


def misaligned(doc, blob):
    """Everything one byte off, which the format forbids and exporters have done."""
    blob[:0] = b"\0"
    doc["buffers"][0]["byteLength"] = len(blob)
    for v in doc["bufferViews"]:
        v["byteOffset"] = v.get("byteOffset", 0) + 1


def misaligned_sparse(doc, blob):
    sparse()(doc, blob)
    misaligned(doc, blob)


loads("data that is not aligned", misaligned, vertices=60, bounds=BOUNDS)
loads("data that is not aligned, skin and clips", misaligned, base=SPROUT, vertices=120)
loads("sparse data that is not aligned", misaligned_sparse, vertices=60,
      bounds=((-0.375, 0.0, -0.32475951), MOVED))
loads("a sparse accessor", sparse(), vertices=60, bounds=((-0.375, 0.0, -0.32475951), MOVED))
loads("a sparse accessor with no base", sparse(index=(0, 59), base=False), vertices=60,
      bounds=((0, 0, 0), MOVED))


def sparse_strided(doc, blob):
    # The stride is the base view's. The values are always packed, so the second one is 12
    # bytes after the first, not 16 (which cgltf would read, past the end of the view).
    doc["accessors"][0]["bufferView"] = add(
        doc, blob, b"".join(struct.pack("<4f", 1, 1, 1, 9) for i in range(60)), {"byteStride": 16})
    sparse(index=(3, 9), values=[(5.0, 6.0, 7.0), (-2.0, -3.0, -4.0)])(doc, blob)
    doc["meshes"][0]["primitives"].append(prim(doc))   # read twice


loads("a sparse accessor over a strided view", sparse_strided, vertices=120,
      bounds=((-2, -3, -4), MOVED))

_tmp.cleanup()
print("FAIL: %d of the checks" % len(fails) if fails else "PASS")
sys.exit(1 if fails else 0)
