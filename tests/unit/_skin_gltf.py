"""Write small skinned glTF files for the skeleton tests (#795, #796, #791). Not a test itself.

write_skinned_gltf(path, bones, boxes, clips=None, ibm=None, joint_override=None)

  bones  [(name, parent_index, translation, rotation_xyzw, scale)], parents before children
  boxes  [(center, half_size, joint)]: an axis-aligned box in bind space, every vertex bound
         to `joint` with weight 1
  clips  {name: [(joint, path, times, values[, interpolation])]}, path "translation" |
         "rotation" | "scale", interpolation "LINEAR" (default) | "STEP" | "CUBICSPLINE" (then
         `values` is in-tangent, value, out-tangent for each key), or None to leave the
         property out (glTF's default, LINEAR). Written as given, not checked (#838)
  ibm    None: no inverseBindMatrices accessor (the loader inverts the bind pose); else a list
         of 16-float column-major matrices
  joint_override  a joint index written into every vertex instead of the box's (#796)
  matrix_nodes    write each bone's rest pose as a node "matrix" instead of T / R / S
  joint_order     the skin's "joints" array as bone indices (default: bone order). Bones stay
                  the nodes they are; vertex joints and the inverse bind matrices (still given
                  per bone in `ibm`) are written in this order (#798)
  non_joints      indices into `bones` written as plain nodes, left out of the skin's "joints"
                  (Blender's "Armature"). `clips` may target them; `boxes` may not. A
                  per-bone `ibm` keeps an entry for them, which is not written (#801)
  mesh_trs        (translation, rotation, scale) of the skinned mesh's own node, which glTF
                  says is ignored (#801)

The file is a .gltf with its buffer in a data URI; only the standard library is used.
"""
import base64
import json
import struct

FLOAT, UBYTE, USHORT = 5126, 5121, 5123


def _box(center, half):
    cx, cy, cz = center
    hx, hy, hz = half
    faces = [
        ((0, 0, 1), [(-1, -1, 1), (1, -1, 1), (1, 1, 1), (-1, 1, 1)]),
        ((0, 0, -1), [(1, -1, -1), (-1, -1, -1), (-1, 1, -1), (1, 1, -1)]),
        ((1, 0, 0), [(1, -1, 1), (1, -1, -1), (1, 1, -1), (1, 1, 1)]),
        ((-1, 0, 0), [(-1, -1, -1), (-1, -1, 1), (-1, 1, 1), (-1, 1, -1)]),
        ((0, 1, 0), [(-1, 1, 1), (1, 1, 1), (1, 1, -1), (-1, 1, -1)]),
        ((0, -1, 0), [(-1, -1, -1), (1, -1, -1), (1, -1, 1), (-1, -1, 1)]),
    ]
    out = []
    for n, corners in faces:
        out.append((n, [(cx + sx * hx, cy + sy * hy, cz + sz * hz) for sx, sy, sz in corners]))
    return out


def trs_matrix(t, r, s):
    """T * R * S as 16 column-major floats (glTF's node "matrix")."""
    x, y, z, w = r
    rot = [[1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)],
           [2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)],
           [2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)]]
    out = []
    for c in range(3):
        out += [rot[0][c] * s[c], rot[1][c] * s[c], rot[2][c] * s[c], 0.0]
    return out + [t[0], t[1], t[2], 1.0]


def write_skinned_gltf(path, bones, boxes, clips=None, ibm=None, joint_override=None,
                       matrix_nodes=False, joint_order=None, non_joints=(), mesh_trs=None):
    is_joint = [b for b in range(len(bones)) if b not in non_joints]
    order = is_joint if joint_order is None else list(joint_order)
    assert sorted(order) == is_joint, "joint_order must permute the joints"
    pos, nrm, jnt, idx = [], [], [], []
    for center, half, joint in boxes:
        for n, corners in _box(center, half):
            b = len(pos)
            for c in corners:
                pos.append(c)
                nrm.append(n)
                jnt.append(order.index(joint) if joint_override is None else joint_override)
            idx += [b, b + 1, b + 2, b, b + 2, b + 3]
    n = len(pos)
    views, accessors = [], []
    blob = bytearray()

    def acc(data, component, kind, count, **extra):
        while len(blob) % 4:
            blob.append(0)
        views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(data)})
        blob.extend(data)
        a = {"bufferView": len(views) - 1, "componentType": component, "count": count,
             "type": kind}
        a.update(extra)
        accessors.append(a)
        return len(accessors) - 1

    mins = [min(p[i] for p in pos) for i in range(3)]
    maxs = [max(p[i] for p in pos) for i in range(3)]
    a_pos = acc(b"".join(struct.pack("<3f", *p) for p in pos), FLOAT, "VEC3", n,
                min=mins, max=maxs)
    a_nrm = acc(b"".join(struct.pack("<3f", *p) for p in nrm), FLOAT, "VEC3", n)
    big = max(jnt) > 255
    a_jnt = acc(b"".join(struct.pack("<4H" if big else "<4B", j, 0, 0, 0) for j in jnt),
                USHORT if big else UBYTE, "VEC4", n)
    a_wgt = acc(struct.pack("<4f", 1.0, 0.0, 0.0, 0.0) * n, FLOAT, "VEC4", n)
    a_idx = acc(b"".join(struct.pack("<H", i) for i in idx), USHORT, "SCALAR", len(idx))

    # Node 0 is the mesh; bones are nodes 1..len(bones).
    nodes = [{"name": "mesh", "mesh": 0, "skin": 0}]
    if mesh_trs is not None:
        nodes[0].update(zip(("translation", "rotation", "scale"), map(list, mesh_trs)))
    for name, parent, t, r, s in bones:
        if matrix_nodes:
            node = {"name": name, "matrix": trs_matrix(t, r, s)}
        else:
            node = {"name": name, "translation": list(t), "rotation": list(r), "scale": list(s)}
        nodes.append(node)
    roots = []
    for i, (_, parent, _, _, _) in enumerate(bones):
        if parent < 0:
            roots.append(1 + i)
        else:
            nodes[1 + parent].setdefault("children", []).append(1 + i)
    skin = {"joints": [1 + b for b in order]}
    if ibm is not None:
        assert joint_order is None or len(ibm) == len(bones), \
            "ibm must have one matrix per bone when joint_order is given"
        written = [ibm[b] for b in order] if len(ibm) == len(bones) else ibm
        skin["inverseBindMatrices"] = acc(b"".join(struct.pack("<16f", *m) for m in written),
                                          FLOAT, "MAT4", len(written))

    animations = []
    for clip_name, channels in (clips or {}).items():
        samplers, chans = [], []
        for joint, cpath, times, values, *mode in channels:
            mode = mode[0] if mode else "LINEAR"
            t_acc = acc(struct.pack("<%df" % len(times), *times), FLOAT, "SCALAR", len(times),
                        min=[times[0]], max=[times[-1]])
            kind = "VEC4" if cpath == "rotation" else "VEC3"
            fmt = "<4f" if cpath == "rotation" else "<3f"
            v_acc = acc(b"".join(struct.pack(fmt, *v) for v in values), FLOAT, kind, len(values))
            samplers.append({"input": t_acc, "output": v_acc})
            if mode is not None:
                samplers[-1]["interpolation"] = mode
            chans.append({"sampler": len(samplers) - 1,
                          "target": {"node": 1 + joint, "path": cpath}})
        animations.append({"name": clip_name, "samplers": samplers, "channels": chans})

    gltf = {
        "asset": {"version": "2.0"},
        "scene": 0,
        "scenes": [{"nodes": [0] + roots}],
        "nodes": nodes,
        "skins": [skin],
        "meshes": [{"primitives": [{
            "attributes": {"POSITION": a_pos, "NORMAL": a_nrm, "JOINTS_0": a_jnt,
                           "WEIGHTS_0": a_wgt},
            "indices": a_idx, "mode": 4}]}],
        "accessors": accessors,
        "bufferViews": views,
        "buffers": [{"byteLength": len(blob),
                     "uri": "data:application/octet-stream;base64,"
                            + base64.b64encode(bytes(blob)).decode()}],
    }
    if animations:
        gltf["animations"] = animations
    with open(path, "w") as f:
        json.dump(gltf, f)
    return path
