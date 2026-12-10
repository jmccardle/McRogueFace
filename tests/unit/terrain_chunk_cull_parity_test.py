"""#618: chunked, frustum-culled terrain draws exactly the pixels of the unchunked terrain.

The reference is the same layer with chunk_size = 0 (one glDrawArrays over the whole terrain, the
pre-#618 path). Every other configuration (several chunk sizes, one that does not divide the
map, culling on and off) must give a byte-identical screenshot from every pose:

  - overviews (everything visible) and a camera looking away (nothing visible);
  - a camera inside the terrain's bounds, low over the ground (inside a chunk's box);
  - chunks straddling the frustum sides and corners (camera over an edge / corner, looking along it);
  - chunks straddling the near plane (a large near_clip cutting through the ground) and the far plane;
  - a seeded batch of random poses;
  - again after apply_terrain_colors and after texture + apply_texture_ranges (a re-upload into
    the chunk-major buffer).

automation.screenshot() renders the current state synchronously, so each capture is the pose
just set (the spike's timer-driven helper captured one frame late).

Also here: the chunk_size / culling / chunk_count attributes, Viewport3D.terrain_stats (per
viewport, zero for a viewport without terrain, not shared between viewports).

Not covered: a non-identity layer model matrix. MeshLayer has no Python-settable transform yet
(setModelMatrix has no caller), so that case cannot be reached from a script.
"""
import os
import random
import sys

import mcrfpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _vp3d_pixels import make_viewport, shot, check, W, H  # noqa: E402

N = 49          # heightmap cells per side -> 48x48 quads
CELL = 1.0
YS = 6.0

vp = make_viewport("tcc_parity", (N / 2, 30.0, -10.0), (N / 2, 0.0, N / 2),
                   light_dir=(0.4, -1.0, -0.3), light_color=(200, 200, 200), ambient_color=(60, 60, 60))
hm = mcrfpy.HeightMap((N, N))
hm.fill(0.3)
hm.add_noise(mcrfpy.NoiseSource(dimensions=2, seed=7), world_size=(4.0, 4.0), scale=0.4)
hm.clamp(0.0, 1.0)
vp.build_terrain(layer_name="terrain", heightmap=hm, y_scale=YS, cell_size=CELL)
layer = vp.layer("terrain")


def gradient(axis, lo, hi):
    m = mcrfpy.HeightMap((N, N))
    for y in range(N):
        for x in range(N):
            t = (x if axis == 0 else y) / (N - 1)
            m[x, y] = lo + (hi - lo) * t
    return m


# Distinct colour per cell, so a chunk drawn from the wrong buffer range would show.
layer.apply_terrain_colors(gradient(0, 0.1, 1.0), gradient(1, 0.1, 1.0), gradient(0, 1.0, 0.2))

# --- attributes ------------------------------------------------------------------------
env_free = "MCRF_TERRAIN_CHUNK_SIZE" not in os.environ and "MCRF_TERRAIN_CULL" not in os.environ
if env_free:
    check(layer.chunk_size == 16 and layer.culling is True, "defaults: chunk_size 16, culling True")
    check(layer.chunk_count == 9, "48x48 quads at chunk_size 16 -> 9 chunks (got %d)" % layer.chunk_count)
layer.chunk_size = 5
check(layer.chunk_size == 5 and layer.chunk_count == 100, "chunk_size 5 -> 10x10 chunks (48 = 9*5 + 3)")
layer.chunk_size = 0
check(layer.chunk_count == 0, "chunk_size 0 -> no chunks")
layer.culling = False
check(layer.culling is False, "culling reads back False")
layer.culling = True
for bad, exc in ((-1, ValueError), (1.5, TypeError), ("8", TypeError), (True, TypeError)):
    try:
        layer.chunk_size = bad
        ok = False
    except exc:
        ok = True
    check(ok and layer.chunk_size == 0, "chunk_size = %r raises %s and changes nothing" % (bad, exc.__name__))
for attr in ("chunk_size", "culling", "chunk_count"):
    try:
        delattr(layer, attr)
        ok = False
    except (AttributeError, TypeError):
        ok = True
    check(ok, "del layer.%s raises" % attr)
try:
    layer.chunk_count = 3
    ok = False
except AttributeError:
    ok = True
check(ok, "chunk_count is read-only")
empty = mcrfpy.MeshLayer("detached")
check(empty.chunk_count == 0, "a layer with no terrain has chunk_count 0")

# --- parity ----------------------------------------------------------------------------
CONFIGS = ((16, True), (16, False), (8, True), (5, True), (1, True), (64, True))
C = N / 2
POSES = [
    ("overview north", (C, 40.0, -25.0), (C, 0.0, C), {}),
    ("overview diagonal", (-20.0, 35.0, -20.0), (C, 0.0, C), {}),
    ("top down", (C, 70.0, C + 0.01), (C, 0.0, C), {}),
    ("looking away", (C, 10.0, -5.0), (C, 10.0, -50.0), {}),
    ("above, looking up", (C, 20.0, C), (C + 0.1, 60.0, C), {}),
    ("inside, low, along +z", (C, YS * 0.9, 4.0), (C, YS * 0.3, N), {}),
    ("inside, low, along -x", (N - 6.0, YS * 0.8, C), (0.0, YS * 0.2, C - 5), {}),
    ("inside a chunk box, at ground", (20.3, YS * 0.45, 20.7), (30.0, YS * 0.3, 33.0), {}),
    ("below the terrain looking up", (C, -3.0, C), (C + 5, 10.0, C + 5), {}),
    ("edge straddle: over x=0 edge", (0.0, 8.0, 5.0), (0.5, 2.0, N), {}),
    ("corner straddle", (-2.0, 9.0, -2.0), (10.0, 0.0, 12.0), {}),
    ("side straddle, narrow view", (C, 12.0, C), (N + 20.0, 0.0, C + 3), {}),
    ("near plane through the ground", (C, 9.0, 8.0), (C, 0.0, 30.0), {"near_clip": 8.0}),
    ("near plane through a hill", (12.0, YS * 0.6, 12.0), (40.0, YS * 0.5, 40.0), {"near_clip": 6.0}),
    ("far plane through the terrain", (C, 12.0, -4.0), (C, 0.0, N), {"far_clip": 25.0}),
    ("near and far both cut", (4.0, 7.0, 4.0), (N, 0.0, N), {"near_clip": 5.0, "far_clip": 30.0}),
]
rng = random.Random(618)
for i in range(24):
    pos = (rng.uniform(-15, N + 15), rng.uniform(0.5, 35), rng.uniform(-15, N + 15))
    tgt = (rng.uniform(0, N), rng.uniform(-2, YS), rng.uniform(0, N))
    POSES.append(("random %d" % i, pos, tgt, {}))

seen = {"culled": 0, "none_visible": 0, "all_visible": 0, "partial": 0}


def run_poses(tag, poses, configs=CONFIGS):
    bad = 0
    for name, pos, tgt, clip in poses:
        vp.near_clip, vp.far_clip = 0.1, 1000.0
        vp.far_clip = clip.get("far_clip", 1000.0)
        vp.near_clip = clip.get("near_clip", 0.1)
        vp.camera_pos, vp.camera_target = pos, tgt
        layer.chunk_size, layer.culling = 0, True
        ref = shot()[3]
        st = vp.terrain_stats
        if st != {"draws": 1, "chunks_total": 1, "chunks_visible": 1, "chunks_culled": 0}:
            check(False, "%s / %s: unchunked stats are 1/1/1/0, got %r" % (tag, name, st))
        for cs, cull in configs:
            layer.chunk_size, layer.culling = cs, cull
            img = shot()[3]
            st = vp.terrain_stats
            label = "%s / %s / chunk %d cull %s" % (tag, name, cs, cull)
            if img != ref:
                diff = sum(1 for a, b in zip(img, ref) if a != b)
                print("FAIL: %s: %d bytes differ from the unchunked render" % (label, diff))
                bad += 1
            if st["chunks_total"] != layer.chunk_count or \
                    st["chunks_visible"] + st["chunks_culled"] != st["chunks_total"]:
                check(False, "%s: stats are consistent, got %r (chunk_count %d)" % (label, st, layer.chunk_count))
            if not cull and st["chunks_culled"] != 0:
                check(False, "%s: culling off culls nothing, got %r" % (label, st))
            if not cull and st["draws"] != 1:
                check(False, "%s: all chunks merge into one draw, got %r" % (label, st))
            if cull:
                seen["culled"] += st["chunks_culled"]
                if st["chunks_visible"] == 0:
                    seen["none_visible"] += 1
                    if st["draws"] != 0:
                        check(False, "%s: no visible chunk -> no draw, got %r" % (label, st))
                elif st["chunks_culled"] == 0:
                    seen["all_visible"] += 1
                else:
                    seen["partial"] += 1
    check(bad == 0, "%s: %d poses x %d configs pixel-identical to the unchunked render (%d mismatches)"
          % (tag, len(poses), len(configs), bad))


run_poses("vertex colours", POSES[:16])
run_poses("vertex colours, random poses", POSES[16:], ((16, True), (5, True)))
check(len(set(shot()[3])) > 8, "the scene is not blank (sanity)")

# Looking away: the acceptance case of #618 (zero chunks drawn).
vp.near_clip, vp.far_clip = 0.1, 1000.0
vp.camera_pos, vp.camera_target = (C, 10.0, -5.0), (C, 10.0, -50.0)
layer.chunk_size, layer.culling = 16, True
shot()
check(vp.terrain_stats == {"draws": 0, "chunks_total": 9, "chunks_visible": 0, "chunks_culled": 9},
      "camera looking away draws zero chunks: %r" % (vp.terrain_stats,))
check(seen["partial"] > 20 and seen["none_visible"] > 0 and seen["all_visible"] > 0,
      "the poses exercised partial, full and zero visibility: %r" % (seen,))

# Re-upload with the chunk layout in place: new colours, then a texture with per-cell UVs.
SUBSET = POSES[:16:3] + POSES[16:21]
FEW = ((8, True), (5, True))
layer.chunk_size = 8
shot()
layer.apply_terrain_colors(gradient(1, 1.0, 0.1), gradient(0, 0.2, 1.0), gradient(1, 0.3, 0.9))
run_poses("after apply_terrain_colors", SUBSET, FEW)

px = bytearray()
for y in range(16):
    for s in range(4):
        for x in range(16):
            px += bytes(((60 + 60 * s + x * 3) % 256, (200 - 40 * s + y * 3) % 256, 40 + 50 * s, 255))
layer.chunk_size = 8
shot()
layer.texture = mcrfpy.Texture.from_bytes(bytes(px), 64, 16, 16, 16, name="tcc_sheet")
layer.sprite_sheet_layout = (4, 1)
layer.apply_texture_ranges([(0.0, 0.3, 0), (0.3, 0.45, 1), (0.45, 0.6, 2), (0.6, 1.0, 3)])
run_poses("after apply_texture_ranges", SUBSET, FEW)

# --- stats are per viewport ------------------------------------------------------------
scene = mcrfpy.Scene("tcc_stats")
kw = dict(render_resolution=(W // 2, H), fov=60.0, bg_color=mcrfpy.Color(0, 0, 0))
a = mcrfpy.Viewport3D(pos=(0, 0), size=(W // 2, H), camera_pos=(C, 8.0, 4.0), camera_target=(C, 0.0, N), **kw)
b = mcrfpy.Viewport3D(pos=(W // 2, 0), size=(W // 2, H), camera_pos=(0, 5, -10), camera_target=(0, 0, 0), **kw)
c = mcrfpy.Viewport3D(pos=(0, 0), size=(8, 8), render_resolution=(8, 8))
scene.children.append(a)
scene.children.append(b)
scene.children.append(c)
a.build_terrain(layer_name="t", heightmap=hm, y_scale=YS, cell_size=CELL)
a.layer("t").chunk_size = 8
b.add_layer("props")
b.add_mesh("props", mcrfpy.Model3D.cube(1.0), (0.0, 0.5, 0.0))
scene.activate()
shot()
sa, sb, sc = a.terrain_stats, b.terrain_stats, c.terrain_stats
zero = {"draws": 0, "chunks_total": 0, "chunks_visible": 0, "chunks_culled": 0}
check(sa["chunks_total"] == 36 and 0 < sa["chunks_visible"] < 36 and sa["chunks_culled"] > 0,
      "the terrain viewport reports its own chunks: %r" % (sa,))
check(sb == zero, "an instance-only viewport rendered after it reports zeros: %r" % (sb,))
check(sc == zero, "a viewport with no layers reports zeros: %r" % (sc,))
a.layer("t").visible = False
shot()
check(a.terrain_stats == zero, "hiding the terrain layer resets the viewport's stats: %r" % (a.terrain_stats,))
m = mcrfpy.get_metrics()
check(all(k in m for k in ("mesh_terrain_draws", "mesh_chunks_total", "mesh_chunks_visible", "mesh_chunks_culled")),
      "get_metrics() has the mesh_* keys")

print("PASS")
sys.exit(0)
