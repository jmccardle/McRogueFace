"""Edit a glTF 2.0 file and write the result. Helper of the #842 tests, not a test itself.

read_glb(path) -> (doc, blob): the JSON chunk as a dict, the binary chunk as a bytearray.
write_glb(path, doc, blob)   : writes them back; `blob` None leaves the binary chunk out.
"""
import json
import struct


def read_glb(path):
    with open(path, "rb") as f:
        raw = f.read()
    n = struct.unpack_from("<I", raw, 12)[0]
    return json.loads(raw[20:20 + n]), bytearray(raw[28 + n:])


def glb_bytes(text, blob):
    text = text.encode() if isinstance(text, str) else text
    text += b" " * (-len(text) % 4)
    out = struct.pack("<II", len(text), 0x4E4F534A) + text
    if blob is not None:
        blob = bytes(blob) + b"\0" * (-len(blob) % 4)
        out += struct.pack("<II", len(blob), 0x004E4942) + blob
    return struct.pack("<4sII", b"glTF", 2, 12 + len(out)) + out


def write_glb(path, doc, blob):
    with open(path, "wb") as f:
        f.write(glb_bytes(json.dumps(doc), blob))
    return path
