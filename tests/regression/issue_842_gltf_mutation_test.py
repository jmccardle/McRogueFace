"""#842: damaged glTF files either load or raise; none crashes, hangs or reads out of bounds.

Fixed seeds: file N is the same bytes on every run. Each is a sample model (or crystal.glb with a
sparse accessor, a strided view and an embedded PNG added) with a few bytes flipped, a few numbers
of its JSON replaced, or both. What loads is then used: its properties read, its clips sampled,
and every tenth one drawn.

The suite runs a few hundred, which catches a crash; AddressSanitizer (`make asan-test`) is what
sees a bad read. For a long run, or to repeat one file:

    MCRF_GLTF_MUTATIONS=5000 ...            files 0..4999
    MCRF_GLTF_MUTATIONS=1234:1235 ...       file 1234 (left in MCRF_GLTF_KEEP, if set)
"""
import json
import os
import random
import re
import struct
import sys
import tempfile
import zlib

import mcrfpy
from mcrfpy import automation

from _glb_edit import glb_bytes, read_glb

MODELS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "assets", "models")


def png():
    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data
                + struct.pack(">I", zlib.crc32(kind + data)))
    rows = b"".join(b"\0" + bytes([y * 60, 90, 200, 255] * 4) for y in range(4))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">2I5B", 4, 4, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def rich():
    """crystal.glb with what the sample models do not use."""
    doc, blob = read_glb(os.path.join(MODELS, "crystal.glb"))

    def view(data, **more):
        blob.extend(b"\0" * (-len(blob) % 4))
        doc["bufferViews"].append(dict({"buffer": 0, "byteOffset": len(blob),
                                        "byteLength": len(data)}, **more))
        blob.extend(data)
        return len(doc["bufferViews"]) - 1

    packed = bytes(blob[:720])
    doc["accessors"][0]["bufferView"] = view(
        b"".join(packed[i:i + 12] + b"\0\0\0\0" for i in range(0, 720, 12)), byteStride=16)
    doc["accessors"][0]["sparse"] = {
        "count": 3, "indices": {"bufferView": view(struct.pack("<3H", 1, 20, 59)),
                                "componentType": 5123},
        "values": {"bufferView": view(struct.pack("<9f", *range(9)))}}
    doc["images"] = [{"bufferView": view(png()), "mimeType": "image/png"}]
    doc["samplers"] = [{"wrapS": 33071}]
    doc["textures"] = [{"source": 0, "sampler": 0}]
    doc["materials"] = [{"name": "m", "pbrMetallicRoughness":
                         {"baseColorFactor": [1, 0.5, 1, 1], "baseColorTexture": {"index": 0}}}]
    doc["meshes"][0]["primitives"][0]["material"] = 0
    doc["buffers"][0]["byteLength"] = len(blob)
    return doc, blob


BASES = [read_glb(os.path.join(MODELS, "crystal.glb")),
         read_glb(os.path.join(MODELS, "sprout.glb")), rich()]
BASES = [(json.dumps(doc, separators=(",", ":")), bytes(blob)) for doc, blob in BASES]
NUMBER = re.compile(r"(?<=[:,\[])-?\d+(?:\.\d+)?(?:[eE][-+]?\d+)?")
VALUES = [-1, 0, 1, 2, 3, 4, 7, 12, 16, 59, 61, 64, 121, 255, 256, 5120, 5121, 5122, 5123, 5125,
          5126, 65535, 65536, 10 ** 6, 2 ** 31 - 1, 2 ** 31, 2 ** 32 - 1, 2 ** 32, 2 ** 61, 2 ** 62,
          2 ** 63 - 1, 2 ** 64 - 1, 1e39, -0.5]


def mutant(n):
    rng = random.Random(n)
    text, blob = BASES[n % len(BASES)]
    how = rng.random()
    if how < 0.75:                                   # numbers of the JSON
        for _ in range(rng.choice((1, 1, 1, 2, 3))):
            m = rng.choice(list(NUMBER.finditer(text)))
            old = float(m.group())
            new = rng.choice(VALUES) if rng.random() < 0.6 else int(old) + rng.choice(
                (-2, -1, 1, 2, 5, 100, int(old)))
            text = text[:m.start()] + str(new) + text[m.end():]
    raw = bytearray(glb_bytes(text, blob))
    if how >= 0.6:                                   # bytes, of the JSON or of any part
        end = 20 + len(text) if rng.random() < 0.5 else len(raw)
        for _ in range(rng.choice((1, 1, 2, 4, 8))):
            raw[rng.randrange(end)] ^= 1 << rng.randrange(8)
    if rng.random() < 0.03:
        del raw[rng.randrange(len(raw)):]
    return bytes(raw)


scene = mcrfpy.Scene("gltf")
viewport = mcrfpy.Viewport3D(pos=(0, 0), size=(160, 120), render_resolution=(80, 60),
                             camera_pos=(0, 2, 5), camera_target=(0, 1, 0))
viewport.set_grid_size(4, 4)
scene.children.append(viewport)
mcrfpy.current_scene = scene


def text_of(get):
    try:
        return get()
    except UnicodeDecodeError:       # a name whose bytes were damaged
        return ()


def use(model, draw):
    repr(model), model.bounds, model.vertex_count, model.triangle_count, model.mesh_count
    model.bone_parents, model.textures
    text_of(lambda: model.material_names)
    text_of(lambda: model.bone_names)
    entity = mcrfpy.Entity3D(pos=(1, 1), model=model)
    viewport.entities.append(entity)
    for clip in text_of(lambda: model.animation_clips):
        entity.anim_clip = clip
        mcrfpy.step(0.05)
    if draw:
        automation.screenshot(shot)
    viewport.entities.remove(entity)


wanted = os.environ.get("MCRF_GLTF_MUTATIONS", "600")
first, last = (int(x) for x in wanted.split(":")) if ":" in wanted else (0, int(wanted))
keep = os.environ.get("MCRF_GLTF_KEEP")
bad, loaded, refused = [], 0, {}
with tempfile.TemporaryDirectory(prefix="mcrf842m_") as tmp:
    shot = os.path.join(tmp, "shot.png")
    path = keep or os.path.join(tmp, "mutant.glb")
    for n in range(first, last):
        with open(path, "wb") as f:
            f.write(mutant(n))
        if last - first > 1000 or keep:
            print("file", n, file=sys.stderr, flush=True)    # names the file a crash was in
        try:
            model = mcrfpy.Model3D(path)
        except (ValueError, RuntimeError) as e:
            refused[type(e).__name__] = refused.get(type(e).__name__, 0) + 1
            if path not in str(e) and not isinstance(e, UnicodeDecodeError):
                bad.append("file %d: the error does not name the file: %s" % (n, e))
            continue
        loaded += 1
        use(model, loaded % 10 == 0)

print("files %d..%d: %d loaded, refused: %s" % (first, last - 1, loaded, refused))
if last - first >= 300 and not (loaded and refused.get("ValueError") and refused.get("RuntimeError")):
    bad.append("the damage is not varied enough to test anything")
for line in bad[:20]:
    print("FAIL:", line)
print("FAIL" if bad else "PASS")
sys.exit(1 if bad else 0)
