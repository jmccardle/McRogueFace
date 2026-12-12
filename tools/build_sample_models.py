#!/usr/bin/env python3
"""Build the engine's two sample glTF models, assets/models/crystal.glb and sprout.glb (#717).

The engine ships one static and one skinned, animated glTF 2.0 model so that Model3D(path),
skeletons and animation clips have something to load in a fresh clone, in the docs and in every
package. Both are this project's own work (MIT, like the engine): this script is their source.
It needs nothing but the Python standard library.

  crystal.glb  A static mesh: a faceted hexagonal crystal standing on its point, 24 triangles.
               POSITION, NORMAL (flat: one per facet), TEXCOORD_0 (the facets unwrapped side by
               side, u around the axis, v from the tip down) and COLOR_0 (a tint per facet).
               It stands on y = 0 and is CRYSTAL_HEIGHT tall.
  sprout.glb   A skinned mesh: a square stalk with a bud on top, bound to three joints in a
               chain ("root", "mid", "tip"; smooth weights along the stalk), with two clips:
               "idle" (2 s, a gentle sway from side to side) and "walk" (0.8 s, a strong nod
               forward and back). Both start and end in the bind pose, so they loop. Same
               vertex attributes, plus JOINTS_0 and WEIGHTS_0. It stands on y = 0, +Y up.

The output is deterministic: every number is made from integers with + - * / and sqrt, which
IEEE 754 rounds identically everywhere (no sin/cos, whose last bit differs between C
libraries), and the JSON is written with a fixed key order. Rerunning this reproduces the
committed files byte for byte; tests/unit/sample_models_test.py checks that.

Usage:  tools/build_sample_models.py [--out DIR]     (default: the repository's assets/models/)
"""
import argparse
import json
import math
import struct
import sys
from pathlib import Path

GENERATOR = "McRogueFace tools/build_sample_models.py"
COPYRIGHT = "Copyright (c) 2026 John McCardle. MIT License (McRogueFace)."

FLOAT, UBYTE = 5126, 5121
ARRAY_BUFFER, ELEMENT_ARRAY_BUFFER = 34962, 34963

CRYSTAL_HEIGHT = 1.25
SPROUT_HEIGHT = 1.75
JOINT_NAMES = ("root", "mid", "tip")
JOINT_Y = (0.0, 0.5, 1.0)          # each joint's height in the bind pose
CLIPS = ("idle", "walk")


# --- geometry -------------------------------------------------------------------------------

def _sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def _cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def _dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def _unit(v):
    n = math.sqrt(_dot(v, v))
    return (v[0] / n, v[1] / n, v[2] / n)


class Mesh:
    """Flat-shaded triangles: every facet has its own vertices, normal and colour."""

    def __init__(self):
        self.pos, self.nrm, self.uv, self.col, self.idx = [], [], [], [], []
        self.joints, self.weights = [], []

    def facet(self, corners, uvs, color, outward, skin=None):
        """A convex polygon (3 or 4 corners). `outward` is any vector pointing out of the
        solid at this facet: it decides the winding, so the corners can come in either order.
        `skin` is one ((joint, weight), ...) per corner; weights are in 255ths."""
        n = _cross(_sub(corners[1], corners[0]), _sub(corners[2], corners[0]))
        order = list(range(len(corners)))
        if _dot(n, outward) < 0:
            order.reverse()
            n = (-n[0], -n[1], -n[2])
        n = _unit(n)
        base = len(self.pos)
        for i in order:
            self.pos.append(corners[i])
            self.nrm.append(n)
            self.uv.append(uvs[i])
            self.col.append(color)
            if skin is not None:
                js = [j for j, _ in skin[i]] + [0] * (4 - len(skin[i]))
                ws = [w for _, w in skin[i]] + [0] * (4 - len(skin[i]))
                assert sum(ws) == 255, ws
                self.joints.append(js)
                self.weights.append(ws)
        for k in range(1, len(corners) - 1):
            self.idx += [base, base + k, base + k + 1]


# A unit hexagon's corners, (x, z), from exact values only.
_H = math.sqrt(3.0) / 2.0
HEXAGON = ((1.0, 0.0), (0.5, _H), (-0.5, _H), (-1.0, 0.0), (-0.5, -_H), (0.5, -_H))

# Facet tints, cycled around the crystal: pale blues and violets.
CRYSTAL_SIDE = ((150, 220, 255), (120, 180, 250), (170, 160, 255),
                (140, 210, 250), (110, 170, 240), (180, 170, 255))
CRYSTAL_TOP = ((225, 245, 255), (200, 225, 255), (220, 215, 255),
               (215, 240, 255), (195, 220, 255), (225, 220, 255))
CRYSTAL_FOOT = ((90, 130, 210), (75, 110, 190), (105, 100, 200),
                (85, 125, 200), (70, 105, 185), (110, 105, 205))


def crystal_mesh():
    r, y_foot, y_shoulder, y_tip = 0.375, 0.25, 0.875, CRYSTAL_HEIGHT
    mesh = Mesh()

    def v_of(y):                      # texture rows run down from the tip
        return 1.0 - y / y_tip

    for k in range(6):
        (x0, z0), (x1, z1) = HEXAGON[k], HEXAGON[(k + 1) % 6]
        u0, u1, um = k / 6.0, (k + 1) / 6.0, (2 * k + 1) / 12.0
        a0, a1 = (r * x0, y_foot, r * z0), (r * x1, y_foot, r * z1)
        b0, b1 = (r * x0, y_shoulder, r * z0), (r * x1, y_shoulder, r * z1)
        out = (x0 + x1, 0.0, z0 + z1)
        mesh.facet([a0, a1, b1, b0],
                   [(u0, v_of(y_foot)), (u1, v_of(y_foot)),
                    (u1, v_of(y_shoulder)), (u0, v_of(y_shoulder))],
                   CRYSTAL_SIDE[k] + (255,), out)
        mesh.facet([b0, b1, (0.0, y_tip, 0.0)],
                   [(u0, v_of(y_shoulder)), (u1, v_of(y_shoulder)), (um, 0.0)],
                   CRYSTAL_TOP[k] + (255,), out)
        mesh.facet([a0, a1, (0.0, 0.0, 0.0)],
                   [(u0, v_of(y_foot)), (u1, v_of(y_foot)), (um, 1.0)],
                   CRYSTAL_FOOT[k] + (255,), out)
    return mesh


# The stalk's four sides: (outward normal direction, the side's two corner directions).
STALK_SIDES = (((0, 0, 1), ((-1, 1), (1, 1))), ((1, 0, 0), ((1, 1), (1, -1))),
               ((0, 0, -1), ((1, -1), (-1, -1))), ((-1, 0, 0), ((-1, -1), (-1, 1))))
STALK_RINGS = 7                    # rings 0.25 apart, y = 0 .. 1.5
STALK_GREEN = ((70, 150, 60), (55, 125, 50), (60, 135, 55), (80, 165, 70))
BUD_COLORS = ((250, 200, 60), (240, 120, 150), (245, 160, 90), (235, 100, 140))


def _stalk_skin(ring):
    """Weights for a ring of the stalk: a linear blend between the joints below and above."""
    y4 = ring                      # y in quarters
    if y4 <= 0:
        return ((0, 255),)
    if y4 == 1:
        return ((0, 128), (1, 127))
    if y4 == 2:
        return ((1, 255),)
    if y4 == 3:
        return ((1, 128), (2, 127))
    return ((2, 255),)


def sprout_mesh():
    mesh = Mesh()

    def half_width(ring):          # tapers from 0.1875 at the ground to 0.09375 at the top
        return 0.1875 - ring * 0.015625

    for s, (out, (c0, c1)) in enumerate(STALK_SIDES):
        for ring in range(STALK_RINGS - 1):
            y0, y1 = ring * 0.25, (ring + 1) * 0.25
            w0, w1 = half_width(ring), half_width(ring + 1)
            corners = [(c0[0] * w0, y0, c0[1] * w0), (c1[0] * w0, y0, c1[1] * w0),
                       (c1[0] * w1, y1, c1[1] * w1), (c0[0] * w1, y1, c0[1] * w1)]
            u0, u1 = s / 4.0, (s + 1) / 4.0
            v0, v1 = 1.0 - y0 / SPROUT_HEIGHT, 1.0 - y1 / SPROUT_HEIGHT
            shade = ring * 12      # lighter towards the top
            color = tuple(min(255, c + shade) for c in STALK_GREEN[s]) + (255,)
            mesh.facet(corners, [(u0, v0), (u1, v0), (u1, v1), (u0, v1)], color, out,
                       skin=[_stalk_skin(ring), _stalk_skin(ring), _stalk_skin(ring + 1),
                             _stalk_skin(ring + 1)])

    # The bud: an octahedron on top of the stalk, all of it on the last joint.
    cy, r = 1.5, 0.25
    tip_skin = ((2, 255),)
    top, bottom = (0.0, cy + r, 0.0), (0.0, cy - r, 0.0)
    ring_pts = [(r, cy, 0.0), (0.0, cy, r), (-r, cy, 0.0), (0.0, cy, -r)]
    for k in range(4):
        p0, p1 = ring_pts[k], ring_pts[(k + 1) % 4]
        u0, u1, um = k / 4.0, (k + 1) / 4.0, (2 * k + 1) / 8.0
        v_mid = 1.0 - cy / SPROUT_HEIGHT
        out_up = (p0[0] + p1[0], r, p0[2] + p1[2])
        out_down = (p0[0] + p1[0], -r, p0[2] + p1[2])
        mesh.facet([p0, p1, top], [(u0, v_mid), (u1, v_mid), (um, 0.0)],
                   BUD_COLORS[k] + (255,), out_up, skin=[tip_skin] * 3)
        mesh.facet([p0, p1, bottom], [(u0, v_mid), (u1, v_mid), (um, 1.0 - (cy - r) / SPROUT_HEIGHT)],
                   tuple(c * 3 // 4 for c in BUD_COLORS[k]) + (255,), out_down, skin=[tip_skin] * 3)
    return mesh


# --- animation ------------------------------------------------------------------------------

def _quat(axis, t):
    """The rotation about `axis` ('x' or 'z') whose half-angle has tangent t, as glTF's
    (x, y, z, w). t = 1/4 is about 28 degrees, 1/8 about 14, 1/16 about 7."""
    n = math.sqrt(1.0 + t * t)
    s, c = t / n, 1.0 / n
    return (s, 0.0, 0.0, c) if axis == "x" else (0.0, 0.0, s, c)


def sprout_clips():
    """{clip: (key times, {joint index: [quaternion per key]})}. Five keys: rest, one way,
    rest, the other way, rest."""
    def swing(axis, t):
        return [_quat(axis, 0.0), _quat(axis, t), _quat(axis, 0.0), _quat(axis, -t),
                _quat(axis, 0.0)]
    return {
        "idle": ([0.0, 0.5, 1.0, 1.5, 2.0], {1: swing("z", 1 / 16), 2: swing("z", 1 / 8)}),
        "walk": ([0.0, 0.2, 0.4, 0.6, 0.8],
                 {0: swing("x", 1 / 16), 1: swing("x", 1 / 4), 2: swing("x", 1 / 4)}),
    }


# --- glTF -----------------------------------------------------------------------------------

class Glb:
    def __init__(self):
        self.blob = b""
        self.views, self.accessors = [], []

    def accessor(self, data, component, kind, count, target=None, normalized=False,
                 bounds=None):
        while len(self.blob) % 4:
            self.blob += b"\0"
        view = {"buffer": 0, "byteOffset": len(self.blob), "byteLength": len(data)}
        if target is not None:
            view["target"] = target
        self.views.append(view)
        self.blob += data
        acc = {"bufferView": len(self.views) - 1, "componentType": component, "count": count,
               "type": kind}
        if normalized:
            acc["normalized"] = True
        if bounds is not None:
            acc["min"], acc["max"] = bounds
        self.accessors.append(acc)
        return len(self.accessors) - 1

    def primitive(self, mesh):
        assert len(mesh.pos) < 256, "indices are unsigned bytes"
        pos = b"".join(struct.pack("<3f", *p) for p in mesh.pos)
        packed = [struct.unpack("<3f", struct.pack("<3f", *p)) for p in mesh.pos]
        bounds = ([min(p[i] for p in packed) for i in range(3)],
                  [max(p[i] for p in packed) for i in range(3)])
        n = len(mesh.pos)
        attributes = {
            "POSITION": self.accessor(pos, FLOAT, "VEC3", n, ARRAY_BUFFER, bounds=bounds),
            "NORMAL": self.accessor(b"".join(struct.pack("<3f", *v) for v in mesh.nrm),
                                    FLOAT, "VEC3", n, ARRAY_BUFFER),
            "TEXCOORD_0": self.accessor(b"".join(struct.pack("<2f", *v) for v in mesh.uv),
                                        FLOAT, "VEC2", n, ARRAY_BUFFER),
            "COLOR_0": self.accessor(b"".join(struct.pack("<4B", *v) for v in mesh.col),
                                     UBYTE, "VEC4", n, ARRAY_BUFFER, normalized=True),
        }
        if mesh.joints:
            attributes["JOINTS_0"] = self.accessor(
                b"".join(struct.pack("<4B", *v) for v in mesh.joints), UBYTE, "VEC4", n,
                ARRAY_BUFFER)
            attributes["WEIGHTS_0"] = self.accessor(
                b"".join(struct.pack("<4B", *v) for v in mesh.weights), UBYTE, "VEC4", n,
                ARRAY_BUFFER, normalized=True)
        indices = self.accessor(struct.pack("<%dB" % len(mesh.idx), *mesh.idx), UBYTE, "SCALAR",
                                len(mesh.idx), ELEMENT_ARRAY_BUFFER)
        return {"attributes": attributes, "indices": indices, "mode": 4}

    def finish(self, gltf):
        gltf["accessors"], gltf["bufferViews"] = self.accessors, self.views
        while len(self.blob) % 4:
            self.blob += b"\0"
        gltf["buffers"] = [{"byteLength": len(self.blob)}]
        text = json.dumps(gltf, separators=(",", ":")).encode("ascii")
        text += b" " * (-len(text) % 4)
        total = 12 + 8 + len(text) + 8 + len(self.blob)
        return (struct.pack("<4sII", b"glTF", 2, total)
                + struct.pack("<I4s", len(text), b"JSON") + text
                + struct.pack("<I4s", len(self.blob), b"BIN\0") + self.blob)


def _asset():
    return {"version": "2.0", "generator": GENERATOR, "copyright": COPYRIGHT}


def build_crystal():
    glb = Glb()
    prim = glb.primitive(crystal_mesh())
    return glb.finish({
        "asset": _asset(),
        "scene": 0,
        "scenes": [{"name": "crystal", "nodes": [0]}],
        "nodes": [{"name": "crystal", "mesh": 0}],
        "meshes": [{"name": "crystal", "primitives": [prim]}],
    })


def build_sprout():
    glb = Glb()
    prim = glb.primitive(sprout_mesh())
    # Inverse bind matrices (column-major): each joint's bind pose is a translation up the stalk.
    ibm = b"".join(struct.pack("<16f", 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -y, 0, 1)
                   for y in JOINT_Y)
    ibm_acc = glb.accessor(ibm, FLOAT, "MAT4", len(JOINT_Y))
    animations = []
    clips = sprout_clips()
    for name in CLIPS:
        times, tracks = clips[name]
        t_acc = glb.accessor(struct.pack("<%df" % len(times), *times), FLOAT, "SCALAR",
                             len(times), bounds=([times[0]], [times[-1]]))
        samplers, channels = [], []
        for joint in sorted(tracks):
            q_acc = glb.accessor(b"".join(struct.pack("<4f", *q) for q in tracks[joint]),
                                 FLOAT, "VEC4", len(times))
            samplers.append({"input": t_acc, "output": q_acc, "interpolation": "LINEAR"})
            channels.append({"sampler": len(samplers) - 1,
                             "target": {"node": 1 + joint, "path": "rotation"}})
        animations.append({"name": name, "samplers": samplers, "channels": channels})
    return glb.finish({
        "asset": _asset(),
        "scene": 0,
        "scenes": [{"name": "sprout", "nodes": [0, 1]}],
        "nodes": [
            {"name": "sprout", "mesh": 0, "skin": 0},
            {"name": JOINT_NAMES[0], "children": [2]},
            {"name": JOINT_NAMES[1], "translation": [0.0, JOINT_Y[1] - JOINT_Y[0], 0.0],
             "children": [3]},
            {"name": JOINT_NAMES[2], "translation": [0.0, JOINT_Y[2] - JOINT_Y[1], 0.0]},
        ],
        "meshes": [{"name": "sprout", "primitives": [prim]}],
        "skins": [{"name": "sprout", "joints": [1, 2, 3], "skeleton": 1,
                   "inverseBindMatrices": ibm_acc}],
        "animations": animations,
    })


MODELS = {"crystal.glb": build_crystal, "sprout.glb": build_sprout}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--out", type=Path,
                        default=Path(__file__).resolve().parent.parent / "assets" / "models",
                        help="output directory (default: the repository's assets/models/)")
    args = parser.parse_args(argv)
    args.out.mkdir(parents=True, exist_ok=True)
    for name, build in MODELS.items():
        data = build()
        (args.out / name).write_bytes(data)
        print("wrote %s (%d bytes)" % (args.out / name, len(data)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
