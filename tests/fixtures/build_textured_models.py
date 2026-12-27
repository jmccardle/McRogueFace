#!/usr/bin/env python3
"""Textured glTF fixtures for the material-texture tests (#805). Not shipped; not a test.

Writes, into a directory given on the command line (or by build(out_dir) from a test):

  two_mat_static.glb    Two quads in the z = 0 plane facing +z, one primitive and one material
                        each, each with an embedded PNG (bufferView):
                          "left_mat"  x -3..-0.5: 2x2 PNG, top row red, bottom row green
                          "right_mat" x 0.5..3:   2x2 PNG, left column blue, right column yellow
  two_mat_skinned.glb   The same quads and materials, skinned (JOINTS_0 / WEIGHTS_0) to a
                        one-joint skin ("root", identity bind).
  two_mat_external.gltf The static quads as a .gltf with an external buffer (two_mat.bin) and
                        external images: "left_mat" -> textures/left.png (the 2x2 above),
                        "right_mat" -> "right tex.jpg" (URI percent-encoded: right%20tex.jpg),
                        a 16x8 JPEG: left half red, right half blue.
  factor.glb            Three quads and three primitives:
                          x -3..-1  "white_magenta": a 1x1 white PNG as a data: URI,
                                    baseColorFactor (1, 0, 1, 1)
                          x -1..1   "no_tex_cyan": no texture, baseColorFactor (0, 1, 1, 1),
                                    COLOR_0 yellow (255, 255, 0): drawn green
                          x  1..3   no material at all (white)
                        plus a fourth material "unnamed" slot: material 3 has no name and is
                        used by nobody (material_names must report it as "").
  unlit.glb             Two quads: "lit" (left, a plain white material) and "unlit" (right,
                        white with KHR_materials_unlit).
  wrap.glb              Three quads, u running 0..2 across each, all sampling a 2x1 PNG
                        (red | green) through samplers REPEAT, CLAMP_TO_EDGE, MIRRORED_REPEAT
                        (left to right).
  bad_*.gltf / bad_*.glb  One failure each (see FAILURES).

Each quad's corners run BL, BR, TR, TL with UVs (0,1), (1,1), (1,0), (0,0): v runs down like
image rows, so the top row of an image is at the top of a quad.

Deterministic, standard library only. PNG via zlib (level 9); the JPEG is a fixed constant.
"""
import base64
import json
import os
import struct
import sys
import zlib

FLOAT, UBYTE, USHORT = 5126, 5121, 5123
ARRAY_BUFFER, ELEMENT_ARRAY_BUFFER = 34962, 34963
REPEAT, CLAMP, MIRROR = 10497, 33071, 33648

RED, GREEN, BLUE, YELLOW, WHITE = ((255, 0, 0, 255), (0, 255, 0, 255), (0, 0, 255, 255),
                                   (255, 255, 0, 255), (255, 255, 255, 255))

# 16x8, left 8 columns (254, 0, 0), right 8 (0, 0, 254) after decoding: baseline JPEG, 4:4:4,
# quality 100 (made once with Pillow; the bytes are the fixture).
JPEG_RED_BLUE = base64.b64decode(
    "/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEB"
    "AQEBAQEBAQEBAQEBAQEBAQEBAQH/2wBDAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEB"
    "AQEBAQEBAQEBAQEBAQEBAQEBAQH/wAARCAAIABADAREAAhEBAxEB/8QAHwAAAQUBAQEBAQEAAAAAAAAAAAECAwQFBgcI"
    "CQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRol"
    "JicoKSo0NTY3ODk6Q0RFRkdISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ip"
    "qrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP09fb3+Pn6/8QAHwEAAwEBAQEBAQEBAQAAAAAA"
    "AAECAwQFBgcICQoL/8QAtREAAgECBAQDBAcFBAQAAQJ3AAECAxEEBSExBhJBUQdhcRMiMoEIFEKRobHBCSMzUvAVYnLR"
    "ChYkNOEl8RcYGRomJygpKjU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVmZ2hpanN0dXZ3eHl6goOEhYaHiImKkpOUlZaX"
    "mJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU1dbX2Nna4uPk5ebn6Onq8vP09fb3+Pn6/9oADAMBAAIRAxEA"
    "PwD8X6/ynP8Av4PyHr/1UD/zXz//2Q==")


def png(width, height, pixels):
    """An RGBA8 PNG; pixels is a row-major list of (r, g, b, a)."""
    raw = b"".join(b"\0" + b"".join(bytes(pixels[y * width + x]) for x in range(width))
                   for y in range(height))

    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data
                + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


PNG_RED_OVER_GREEN = png(2, 2, [RED, RED, GREEN, GREEN])
PNG_BLUE_YELLOW = png(2, 2, [BLUE, YELLOW, BLUE, YELLOW])
PNG_WHITE = png(1, 1, [WHITE])
PNG_RED_GREEN_1D = png(2, 1, [RED, GREEN])


class Gltf:
    """Accumulates one binary buffer, bufferViews, accessors and the JSON."""

    def __init__(self):
        self.blob = b""
        self.views, self.accessors = [], []
        self.images, self.textures, self.samplers, self.materials = [], [], [], []
        self.prims = []
        self.extensions = set()

    def view(self, data, target=None):
        while len(self.blob) % 4:
            self.blob += b"\0"
        v = {"buffer": 0, "byteOffset": len(self.blob), "byteLength": len(data)}
        if target is not None:
            v["target"] = target
        self.views.append(v)
        self.blob += data
        return len(self.views) - 1

    def accessor(self, data, component, kind, count, target=None, normalized=False, bounds=None):
        acc = {"bufferView": self.view(data, target), "componentType": component,
               "count": count, "type": kind}
        if normalized:
            acc["normalized"] = True
        if bounds is not None:
            acc["min"], acc["max"] = bounds
        self.accessors.append(acc)
        return len(self.accessors) - 1

    def image_embedded(self, data, mime):
        self.images.append({"bufferView": self.view(data), "mimeType": mime})
        return len(self.images) - 1

    def image_uri(self, uri, mime=None):
        img = {"uri": uri}
        if mime:
            img["mimeType"] = mime
        self.images.append(img)
        return len(self.images) - 1

    def texture(self, image, sampler=None):
        t = {"source": image}
        if sampler is not None:
            t["sampler"] = sampler
        self.textures.append(t)
        return len(self.textures) - 1

    def sampler(self, wrap_s, wrap_t):
        self.samplers.append({"magFilter": 9728, "minFilter": 9728, "wrapS": wrap_s, "wrapT": wrap_t})
        return len(self.samplers) - 1

    def material(self, name=None, texture=None, factor=None, unlit=False, tex_extra=None):
        m = {}
        if name is not None:
            m["name"] = name
        pbr = {}
        if texture is not None:
            tv = {"index": texture}
            tv.update(tex_extra or {})
            pbr["baseColorTexture"] = tv
        if factor is not None:
            pbr["baseColorFactor"] = list(factor)
        if pbr:
            m["pbrMetallicRoughness"] = pbr
        if unlit:
            m["extensions"] = {"KHR_materials_unlit": {}}
            self.extensions.add("KHR_materials_unlit")
        self.materials.append(m)
        return len(self.materials) - 1

    def quad(self, x0, x1, y0=-1.25, y1=1.25, material=None, u_max=1.0, color=None,
             skinned=False, uvs=True):
        pos = [(x0, y0, 0.0), (x1, y0, 0.0), (x1, y1, 0.0), (x0, y1, 0.0)]
        uv = [(0.0, 1.0), (u_max, 1.0), (u_max, 0.0), (0.0, 0.0)]
        attrs = {
            "POSITION": self.accessor(b"".join(struct.pack("<3f", *p) for p in pos), FLOAT, "VEC3", 4,
                                      ARRAY_BUFFER, bounds=([x0, y0, 0.0], [x1, y1, 0.0])),
            "NORMAL": self.accessor(struct.pack("<3f", 0, 0, 1) * 4, FLOAT, "VEC3", 4, ARRAY_BUFFER),
        }
        if uvs:
            attrs["TEXCOORD_0"] = self.accessor(b"".join(struct.pack("<2f", *t) for t in uv),
                                                FLOAT, "VEC2", 4, ARRAY_BUFFER)
        if color is not None:
            attrs["COLOR_0"] = self.accessor(struct.pack("<4B", *color) * 4, UBYTE, "VEC4", 4,
                                             ARRAY_BUFFER, normalized=True)
        if skinned:
            attrs["JOINTS_0"] = self.accessor(struct.pack("<4B", 0, 0, 0, 0) * 4, UBYTE, "VEC4", 4,
                                              ARRAY_BUFFER)
            attrs["WEIGHTS_0"] = self.accessor(struct.pack("<4B", 255, 0, 0, 0) * 4, UBYTE, "VEC4", 4,
                                               ARRAY_BUFFER, normalized=True)
        prim = {"attributes": attrs, "mode": 4,
                "indices": self.accessor(struct.pack("<6H", 0, 1, 2, 0, 2, 3), USHORT, "SCALAR", 6,
                                         ELEMENT_ARRAY_BUFFER)}
        if material is not None:
            prim["material"] = material
        self.prims.append(prim)

    def document(self, skinned=False):
        doc = {"asset": {"version": "2.0", "generator": "McRogueFace tests/fixtures/build_textured_models.py"},
               "scene": 0, "scenes": [{"nodes": [0] + ([1] if skinned else [])}],
               "nodes": [{"name": "model", "mesh": 0}],
               "meshes": [{"name": "model", "primitives": self.prims}]}
        if skinned:
            doc["nodes"][0]["skin"] = 0
            doc["nodes"].append({"name": "root"})
            ibm = self.accessor(struct.pack("<16f", 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1),
                                FLOAT, "MAT4", 1)
            doc["skins"] = [{"joints": [1], "inverseBindMatrices": ibm}]
        for key, items in (("images", self.images), ("textures", self.textures),
                           ("samplers", self.samplers), ("materials", self.materials)):
            if items:
                doc[key] = items
        if self.extensions:
            doc["extensionsUsed"] = sorted(self.extensions)
        doc["accessors"], doc["bufferViews"] = self.accessors, self.views
        while len(self.blob) % 4:
            self.blob += b"\0"
        return doc

    def glb(self, skinned=False):
        doc = self.document(skinned)
        doc["buffers"] = [{"byteLength": len(self.blob)}]
        text = json.dumps(doc, separators=(",", ":"), sort_keys=True).encode("ascii")
        text += b" " * (-len(text) % 4)
        total = 12 + 8 + len(text) + 8 + len(self.blob)
        return (struct.pack("<4sII", b"glTF", 2, total) + struct.pack("<I4s", len(text), b"JSON") + text
                + struct.pack("<I4s", len(self.blob), b"BIN\0") + self.blob)

    def gltf(self, bin_name):
        doc = self.document()
        doc["buffers"] = [{"byteLength": len(self.blob), "uri": bin_name}]
        return json.dumps(doc, indent=1, sort_keys=True).encode("ascii"), self.blob


def two_mat(skinned=False, external=False):
    g = Gltf()
    if external:
        left = g.image_uri("textures/left.png")
        right = g.image_uri("right%20tex.jpg")
    else:
        left = g.image_embedded(PNG_RED_OVER_GREEN, "image/png")
        right = g.image_embedded(PNG_BLUE_YELLOW, "image/png")
    g.material("left_mat", g.texture(left))
    g.material("right_mat", g.texture(right))
    g.quad(-3.0, -0.5, material=0, skinned=skinned)
    g.quad(0.5, 3.0, material=1, skinned=skinned)
    return g


def factor():
    g = Gltf()
    white = g.image_uri("data:image/png;base64," + base64.b64encode(PNG_WHITE).decode("ascii"))
    g.material("white_magenta", g.texture(white), factor=(1, 0, 1, 1))
    g.material("no_tex_cyan", factor=(0, 1, 1, 1))
    g.material("third")        # unused
    g.material(None)           # unused, unnamed
    g.quad(-3.0, -1.0, material=0)
    g.quad(-1.0, 1.0, material=1, color=(255, 255, 0, 255))
    g.quad(1.0, 3.0)
    return g


def unlit():
    g = Gltf()
    g.material("lit", factor=(1, 1, 1, 1))
    g.material("unlit", factor=(1, 1, 1, 1), unlit=True)
    g.quad(-3.0, -0.5, material=0)
    g.quad(0.5, 3.0, material=1)
    return g


def wrap():
    g = Gltf()
    img = g.image_embedded(PNG_RED_GREEN_1D, "image/png")
    for i, mode in enumerate((REPEAT, CLAMP, MIRROR)):
        g.material(["repeat", "clamp", "mirror"][i], g.texture(img, g.sampler(mode, mode)))
    g.quad(-3.5, -1.5, material=0, u_max=2.0)
    g.quad(-1.0, 1.0, material=1, u_max=2.0)
    g.quad(1.5, 3.5, material=2, u_max=2.0)
    return g


def one_quad(mat_kw, image=None, uvs=True):
    """A one-quad model whose material "bad_mat" is set up by the caller."""
    g = Gltf()
    if image is not None:
        kind, payload, mime = image
        idx = g.image_embedded(payload, mime) if kind == "embedded" else g.image_uri(payload, mime)
        mat_kw = dict(mat_kw, texture=g.texture(idx))
    g.material("bad_mat", **mat_kw)
    g.quad(-1.0, 1.0, material=0, uvs=uvs)
    return g


def bad_no_image():
    """A texture whose only source is EXT_texture_webp (no core image)."""
    g = one_quad({}, image=("embedded", b"RIFF0000WEBP", "image/webp"))
    g.textures[0] = {"extensions": {"EXT_texture_webp": {"source": 0}}}
    g.extensions.add("EXT_texture_webp")
    return g


# name -> (builder, what the error must say besides the model file and "bad_mat")
FAILURES = {
    "bad_missing_uri.gltf": (lambda: one_quad({}, ("uri", "no_such_file.png", None)), "no_such_file.png"),
    "bad_corrupt.glb": (lambda: one_quad({}, ("embedded", b"\x89PNG\r\n\x1a\nnot really", "image/png")),
                        "decode"),
    "bad_mime.glb": (lambda: one_quad({}, ("embedded", b"\0" * 16, "image/ktx2")), "image/ktx2"),
    "bad_ext.gltf": (lambda: one_quad({}, ("uri", "tex.webp", None)), "tex.webp"),
    "bad_texcoord.glb": (lambda: one_quad({"tex_extra": {"texCoord": 1}},
                                          ("embedded", PNG_WHITE, "image/png")), "TEXCOORD_1"),
    "bad_transform.glb": (lambda: one_quad({"tex_extra": {"extensions": {"KHR_texture_transform":
                                                                         {"scale": [2, 2]}}}},
                                           ("embedded", PNG_WHITE, "image/png")), "KHR_texture_transform"),
    "bad_no_image.glb": (bad_no_image, "no PNG or JPEG image"),
    "bad_no_uvs.glb": (lambda: one_quad({}, ("embedded", PNG_WHITE, "image/png"), uvs=False), "TEXCOORD_0"),
}


def build(out):
    os.makedirs(os.path.join(out, "textures"), exist_ok=True)

    def write(name, data):
        with open(os.path.join(out, name), "wb") as f:
            f.write(data)

    write("two_mat_static.glb", two_mat().glb())
    write("two_mat_skinned.glb", two_mat(skinned=True).glb(skinned=True))
    text, blob = two_mat(external=True).gltf("two_mat.bin")
    write("two_mat_external.gltf", text)
    write("two_mat.bin", blob)
    write(os.path.join("textures", "left.png"), PNG_RED_OVER_GREEN)
    write("right tex.jpg", JPEG_RED_BLUE)
    write("factor.glb", factor().glb())
    write("unlit.glb", unlit().glb())
    write("wrap.glb", wrap().glb())
    for name, (builder, _) in FAILURES.items():
        g = builder()
        if name.endswith(".glb"):
            write(name, g.glb())
        else:
            text, blob = g.gltf(name[:-5] + ".bin")
            write(name, text)
            write(name[:-5] + ".bin", blob)
    return out


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("usage: build_textured_models.py OUT_DIR")
    print(build(sys.argv[1]))
