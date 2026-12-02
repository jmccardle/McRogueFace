"""Write a minimal skinned glTF: a 2x2x2 white cube, every vertex bound to one joint.

Helper for the #614 tests (not a test itself). The joint has no transform and there is no
inverseBindMatrices accessor, so the bind pose is the identity: the cube renders where an
unskinned Model3D.cube(2.0) would.
"""
import base64
import json
import os
import struct


def _cube():
    s = 1.0
    faces = [  # (normal, four corners counter-clockwise seen from outside)
        ((0, 0, 1), [(-s, -s, s), (s, -s, s), (s, s, s), (-s, s, s)]),
        ((0, 0, -1), [(s, -s, -s), (-s, -s, -s), (-s, s, -s), (s, s, -s)]),
        ((1, 0, 0), [(s, -s, s), (s, -s, -s), (s, s, -s), (s, s, s)]),
        ((-1, 0, 0), [(-s, -s, -s), (-s, -s, s), (-s, s, s), (-s, s, -s)]),
        ((0, 1, 0), [(-s, s, s), (s, s, s), (s, s, -s), (-s, s, -s)]),
        ((0, -1, 0), [(-s, -s, -s), (s, -s, -s), (s, -s, s), (-s, -s, s)]),
    ]
    pos, nrm, idx = [], [], []
    for f, (n, corners) in enumerate(faces):
        for c in corners:
            pos.append(c)
            nrm.append(n)
        b = f * 4
        idx += [b, b + 1, b + 2, b, b + 2, b + 3]
    return pos, nrm, idx


def write_skinned_cube(path):
    pos, nrm, idx = _cube()
    n = len(pos)
    views = []
    blob = b""

    def add(data):
        nonlocal blob
        while len(blob) % 4:
            blob += b"\0"
        views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(data)})
        blob += data
        return len(views) - 1

    v_pos = add(b"".join(struct.pack("<3f", *p) for p in pos))
    v_nrm = add(b"".join(struct.pack("<3f", *p) for p in nrm))
    v_jnt = add(struct.pack("<4B", 0, 0, 0, 0) * n)
    v_wgt = add(struct.pack("<4f", 1.0, 0.0, 0.0, 0.0) * n)
    v_idx = add(b"".join(struct.pack("<H", i) for i in idx))
    gltf = {
        "asset": {"version": "2.0"},
        "scene": 0,
        "scenes": [{"nodes": [0, 1]}],
        "nodes": [{"mesh": 0, "skin": 0}, {"name": "root"}],
        "skins": [{"joints": [1]}],
        "meshes": [{"primitives": [{
            "attributes": {"POSITION": 0, "NORMAL": 1, "JOINTS_0": 2, "WEIGHTS_0": 3},
            "indices": 4, "mode": 4}]}],
        "accessors": [
            {"bufferView": v_pos, "componentType": 5126, "count": n, "type": "VEC3",
             "min": [-1, -1, -1], "max": [1, 1, 1]},
            {"bufferView": v_nrm, "componentType": 5126, "count": n, "type": "VEC3"},
            {"bufferView": v_jnt, "componentType": 5121, "count": n, "type": "VEC4"},
            {"bufferView": v_wgt, "componentType": 5126, "count": n, "type": "VEC4"},
            {"bufferView": v_idx, "componentType": 5123, "count": len(idx), "type": "SCALAR"},
        ],
        "bufferViews": views,
        "buffers": [{"byteLength": len(blob),
                     "uri": "data:application/octet-stream;base64," + base64.b64encode(blob).decode()}],
    }
    with open(path, "w") as f:
        json.dump(gltf, f)
    return path
