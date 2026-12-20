"""Benchmark: heightmap terrain and voxel layers, real rendered frames. Runs unchanged on 0.5.0.

mcrfpy.step() never draws, so this runs WINDOWED (no --headless) and times the engine's own render
loop: a 1 ms Timer acts once per new frame (mcrfpy.get_metrics()["current_frame"]), and the wall
time between two consecutive acts is one full frame (Python callbacks run before the frame renders;
swap included). Frame-rate limit and vsync are switched off. The window closes itself at the end.

Scenarios (each one fresh Scene/Viewport3D, WARMUP frames discarded, FRAMES measured):
  terrain-<N>-<cam>-<cfg>   N in 160, 384, 512 (an N x N heightmap, N-1 squared quads)
      cam  fixed   one camera that sees (nearly) the whole terrain
           orbit   low camera circling inside the terrain, looking at its centre: about half of
                   the terrain is behind the camera (off-screen) at any time
      cfg  default    whatever MeshLayer does when untouched (0.5.0: one unchunked draw)
           c32cull    chunk_size=32, culling=True      (only where MeshLayer.chunk_size exists)
           c32nocull  chunk_size=32, culling=False     (only where MeshLayer.culling exists)
  voxel-static              one VoxelGrid, never modified
  voxel-edit1               one VoxelGrid, one voxel toggled every frame
  voxel-multi-edit1         VOXEL_MULTI grids, one of them modified every frame

Per scenario: wall frame time p50/p95/p99/mean over FRAMES frames, the engine's frame_time median,
draw_calls median, and wherever get_metrics() has them: mesh_terrain_draws / mesh_chunks_* medians
and voxel_uploads / voxel_upload_bytes per frame (cumulative counters, so deltas). Package
temperature and the thermal-throttle counters are sampled at the start and end of each scenario.
Modes whose API is missing (hasattr) are listed under "skipped" and not run.

  cd build && BENCH_OUT=/tmp/out.json ALSOFT_DRIVERS=null SDL_AUDIO_DRIVER=dummy ./mcrogueface --exec ../tests/benchmarks/terrain_voxel_vs_050.py

Env: BENCH_FRAMES (600) BENCH_WARMUP (60) BENCH_ONLY (comma list of scenario-name prefixes)
     BENCH_OUT (json path) BENCH_LABEL (free text) VOXEL_SIZE (48) VOXEL_MULTI (6).
The GL renderer string is read through ctypes from the live context ("gl_renderer"); the DRI driver
objects mapped into the process ("dri_maps") are recorded too.
"""
import ctypes
import glob
import json
import math
import os
import statistics
import sys
import time

import mcrfpy

FRAMES = int(os.environ.get("BENCH_FRAMES", "600"))
WARMUP = int(os.environ.get("BENCH_WARMUP", "60"))
ONLY = [s for s in os.environ.get("BENCH_ONLY", "").split(",") if s]
OUT = os.environ.get("BENCH_OUT", "")
LABEL = os.environ.get("BENCH_LABEL", "")
VSIZE = int(os.environ.get("VOXEL_SIZE", "48"))
VMULTI = int(os.environ.get("VOXEL_MULTI", "6"))
TERRAIN_SIZES = (160, 384, 512)

if mcrfpy.config.headless:
    print("terrain_voxel_vs_050: run windowed (no --headless): step() never draws")
    sys.exit(2)


# ---------------------------------------------------------------------------------- environment
def _read(p, default=""):
    try:
        with open(p) as f:
            return f.read().strip()
    except OSError:
        return default


def _pkg_temp_path():
    for z in glob.glob("/sys/class/thermal/thermal_zone*"):
        if _read(z + "/type") == "x86_pkg_temp":
            return z + "/temp"
    return None


_TP = _pkg_temp_path()


def pkg_temp():
    return int(_read(_TP, "0")) / 1000.0 if _TP else None


def throttle():
    return {n: sum(int(_read(p, "0")) for p in glob.glob("/sys/devices/system/cpu/cpu*/thermal_throttle/" + n))
            for n in ("core_throttle_count", "package_throttle_count")}


def gl_renderer():
    try:
        gl = ctypes.CDLL("libGL.so.1")
        gl.glGetString.restype = ctypes.c_char_p
        gl.glGetString.argtypes = [ctypes.c_uint]
        r = gl.glGetString(0x1F01)  # GL_RENDERER
        v = gl.glGetString(0x1F02)  # GL_VERSION
        return (r.decode() if r else None), (v.decode() if v else None)
    except Exception as e:  # report, do not hide: the table says which renderer ran
        return "ERROR %r" % (e,), None


def dri_maps():
    names = set()
    try:
        with open("/proc/self/maps") as f:
            for line in f:
                p = line.split()[-1]
                if "dri" in p and p.endswith(".so"):
                    names.add(os.path.basename(p))
    except OSError:
        pass
    return sorted(names)


# ---------------------------------------------------------------------------------- scenarios
def terrain_scenarios():
    probe_scene = mcrfpy.Scene("probe")
    probe = mcrfpy.Viewport3D(pos=(0, 0), size=(64, 64))
    probe_scene.children.append(probe)
    hm = mcrfpy.HeightMap((8, 8))
    probe.build_terrain(layer_name="p", heightmap=hm, y_scale=1.0, cell_size=1.0)
    layer = probe.layer("p")
    has_chunk = hasattr(layer, "chunk_size")
    has_cull = hasattr(layer, "culling")
    cfgs = ["default"]
    skipped = []
    if has_chunk and has_cull:
        cfgs += ["c32cull", "c32nocull"]
    else:
        skipped += ["terrain-*-c32cull (no MeshLayer.chunk_size/culling)",
                    "terrain-*-c32nocull (no MeshLayer.chunk_size/culling)"]
    out = []
    for n in TERRAIN_SIZES:
        for cam in ("fixed", "orbit"):
            for cfg in cfgs:
                out.append(("terrain-%d-%s-%s" % (n, cam, cfg), ("terrain", n, cam, cfg)))
    return out, skipped


def voxel_scenarios():
    return [("voxel-static", ("voxel", 1, False)),
            ("voxel-edit1", ("voxel", 1, True)),
            ("voxel-multi-edit1", ("voxel", VMULTI, True))], []


def build_scene(spec):
    """Return (scene, viewport, per_frame(k), info)."""
    scene = mcrfpy.Scene("bench_%d" % int(time.perf_counter() * 1e6))
    if spec[0] == "terrain":
        _, n, cam, cfg = spec
        vp = mcrfpy.Viewport3D(pos=(0, 0), size=(1024, 768), render_resolution=(640, 480), fov=60.0,
                               camera_pos=(n / 2, 0.7 * n, -0.15 * n), camera_target=(n / 2, 0.0, 0.5 * n),
                               near_clip=0.5, far_clip=4.0 * n, fog_far=8.0 * n,
                               bg_color=mcrfpy.Color(135, 190, 235))
        scene.children.append(vp)
        hm = mcrfpy.HeightMap((n, n))
        hm.fill(0.2)
        hm.add_noise(mcrfpy.NoiseSource(dimensions=2, seed=7), world_size=(8.0, 8.0), scale=0.3)
        vp.build_terrain(layer_name="terrain", heightmap=hm, y_scale=12.0, cell_size=1.0)
        layer = vp.layer("terrain")
        info = {"quads": (n - 1) ** 2}
        if cfg in ("c32cull", "c32nocull"):
            layer.chunk_size = 32
            layer.culling = (cfg == "c32cull")
        if hasattr(layer, "chunk_size"):
            info["chunk_size"] = layer.chunk_size
            info["chunk_count"] = layer.chunk_count
            info["culling"] = layer.culling
        info["vertices"] = layer.vertex_count

        def per_frame(k):
            if cam == "orbit":
                a = k * 0.0105
                r = 0.3 * n
                vp.camera_pos = (n / 2 + r * math.cos(a), 25.0, n / 2 + r * math.sin(a))
                vp.camera_target = (n / 2, 0.0, n / 2)
        if cam == "orbit":
            per_frame(0)
        return scene, vp, per_frame, info

    _, ngrids, edit = spec
    s = VSIZE
    span = ngrids * s * 1.5
    vp = mcrfpy.Viewport3D(pos=(0, 0), size=(1024, 768), render_resolution=(640, 480), fov=60.0,
                           camera_pos=(span / 2, s * 1.5, -s * 2.0), camera_target=(span / 2, s / 2, s / 2),
                           far_clip=4.0 * span, bg_color=mcrfpy.Color(20, 24, 40))
    scene.children.append(vp)
    grids = []
    for i in range(ngrids):
        vg = mcrfpy.VoxelGrid((s, s, s), cell_size=1.0)
        m = vg.add_material("m", mcrfpy.Color(200, 60 + (20 * i) % 180, 50))
        vg.fill_sphere((s // 2, s // 2, s // 2), s // 2 - 1, m)
        vg.offset = (i * s * 1.5, 0.0, 0.0)
        vp.add_voxel_layer(vg)
        grids.append((vg, m))
    info = {"grids": ngrids, "grid_size": s, "vertices_per_grid": grids[0][0].vertex_count}

    def per_frame(k):
        if edit:
            vg, m = grids[0]
            # toggle one voxel in the sphere's surface shell: the mesh changes every frame
            vg.set(s // 2, s - 2, s // 2, 0 if k % 2 else m)
    return scene, vp, per_frame, info


# ---------------------------------------------------------------------------------- runner
def pct(sorted_vals, q):
    i = min(len(sorted_vals) - 1, max(0, int(math.ceil(q * len(sorted_vals))) - 1))
    return sorted_vals[i]


def runner(scenarios, results):
    win = mcrfpy.Window.get()
    win.framerate_limit = 0
    win.vsync = False
    for name, spec in scenarios:
        scene, vp, per_frame, info = build_scene(spec)
        scene.activate()
        t_start, thr0 = pkg_temp(), throttle()
        m = yield
        k = 0
        for _ in range(WARMUP):
            per_frame(k); k += 1
            m = yield
        wall, eng, draws = [], [], []
        mesh = {"mesh_terrain_draws": [], "mesh_chunks_total": [], "mesh_chunks_visible": [], "mesh_chunks_culled": []}
        up0 = m.get("voxel_uploads")
        by0 = m.get("voxel_upload_bytes")
        re0 = m.get("voxel_buffer_reallocations")
        gd0 = m.get("voxel_grids_drawn")
        t_prev = time.perf_counter()
        for _ in range(FRAMES):
            per_frame(k); k += 1
            m = yield
            t = time.perf_counter()
            wall.append((t - t_prev) * 1000.0)
            t_prev = t
            eng.append(m["frame_time"])
            draws.append(m["draw_calls"])
            for key in mesh:
                if key in m:
                    mesh[key].append(m[key])
        t_end, thr1 = pkg_temp(), throttle()
        sw = sorted(wall)
        row = {"scenario": name, "frames": FRAMES, "info": info,
               "wall_ms_p50": round(pct(sw, 0.50), 3), "wall_ms_p95": round(pct(sw, 0.95), 3),
               "wall_ms_p99": round(pct(sw, 0.99), 3), "wall_ms_mean": round(statistics.fmean(wall), 3),
               "wall_ms_max": round(sw[-1], 3),
               "engine_frame_time_ms_p50": round(statistics.median(eng), 3),
               "draw_calls_p50": statistics.median(draws),
               "temp_start_c": t_start, "temp_end_c": t_end,
               "throttle_delta": {k2: thr1[k2] - thr0[k2] for k2 in thr0}}
        for key, vals in mesh.items():
            if vals:
                row[key + "_p50"] = statistics.median(vals)
        if up0 is not None:
            row["voxel_uploads_per_frame"] = (m["voxel_uploads"] - up0) / FRAMES
            row["voxel_upload_bytes_per_frame"] = (m["voxel_upload_bytes"] - by0) / FRAMES
            row["voxel_buffer_reallocations_per_frame"] = (m["voxel_buffer_reallocations"] - re0) / FRAMES
            row["voxel_grids_drawn_per_frame"] = (m["voxel_grids_drawn"] - gd0) / FRAMES
        results["rows"].append(row)
        print("ROW %-34s p50 %7.2f  p95 %7.2f ms  draws %s  temp %s->%s" % (
            name, row["wall_ms_p50"], row["wall_ms_p95"], row["draw_calls_p50"], t_start, t_end))
        sys.stdout.flush()
        scene.children.remove(vp) if hasattr(scene.children, "remove") else None
        del vp, scene, per_frame
    return


def main():
    scenarios, skipped = terrain_scenarios()
    vs, vskip = voxel_scenarios()
    scenarios += vs
    skipped += vskip
    if ONLY:
        scenarios = [(n, s) for n, s in scenarios if any(n.startswith(p) for p in ONLY)]
    renderer, version = gl_renderer()
    results = {"label": LABEL, "frames": FRAMES, "warmup": WARMUP, "gl_renderer": renderer, "gl_version": version,
               "dri_maps": dri_maps(), "display": os.environ.get("DISPLAY"),
               "libgl_always_software": os.environ.get("LIBGL_ALWAYS_SOFTWARE"),
               "skipped": skipped, "rows": [], "temp_start_c": pkg_temp(), "throttle_start": throttle()}
    print("GL_RENDERER %s | %s | dri %s" % (renderer, version, results["dri_maps"]))
    sys.stdout.flush()
    gen = runner(scenarios, results)
    next(gen)
    state = {"last": -1}

    def tick(timer, rt):
        m = mcrfpy.get_metrics()
        f = m["current_frame"]
        if f == state["last"]:
            return
        state["last"] = f
        try:
            gen.send(m)
        except StopIteration:
            results["temp_end_c"] = pkg_temp()
            results["throttle_end"] = throttle()
            if OUT:
                with open(OUT, "w") as fh:
                    json.dump(results, fh, indent=1)
            print("RESULT_DONE rows=%d" % len(results["rows"]))
            sys.stdout.flush()
            sys.exit(0)

    global bench_timer
    bench_timer = mcrfpy.Timer("bench", tick, 1)


main()
