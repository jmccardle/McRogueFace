"""Benchmark (#618): terrain chunking + frustum culling, Viewport3D wall frame time.

One large heightmap terrain (N x N cells, default 384 -> ~295k quads) viewed from a low camera
looking along it, so only part of the map is in the frustum. Windowed (step() never draws), frame
limit off, software GL under Xvfb:
  cd build && ALSOFT_DRIVERS=null SDL_AUDIO_DRIVER=dummy LIBGL_ALWAYS_SOFTWARE=1 nice -n 10 xvfb-run -a -s "-screen 0 1280x1024x24 -noreset" \\
      ./mcrogueface --exec ../tests/benchmarks/terrain_chunk_cull_bench.py
Env: TCC_N (384), TCC_FRAMES (120), TCC_WARMUP (15), TCC_SCENARIO=static|pan|both (both).
Also read from the engine: MCRF_TERRAIN_CHUNK_SIZE (0 = legacy single draw) and MCRF_TERRAIN_CULL (0/1),
the process defaults behind MeshLayer.chunk_size / .culling. Runs on a tree without #618 too
(the mesh_* counters then read 0), which is how the before/after numbers are taken.
Prints one "ROW {json}" per scenario and a final "RESULT {json}".
"""
import json, math, os, statistics, sys, time
import mcrfpy

N = int(os.environ.get("TCC_N", "384"))
FRAMES = int(os.environ.get("TCC_FRAMES", "120"))
WARMUP = int(os.environ.get("TCC_WARMUP", "15"))
SCEN = {"static": ["static"], "pan": ["pan"]}.get(os.environ.get("TCC_SCENARIO", "both"), ["static", "pan"])

if mcrfpy.config.headless:
    print("terrain_chunk_cull_bench: run windowed (no --headless): step() never draws")
    sys.exit(0)

scene = mcrfpy.Scene("tcc_bench")
vp = mcrfpy.Viewport3D(pos=(0, 0), size=(1024, 768), render_resolution=(640, 480), fov=60.0,
                       camera_pos=(N / 2, 25.0, 10.0), camera_target=(N / 2, 0.0, 90.0),
                       bg_color=mcrfpy.Color(135, 190, 235))
scene.children.append(vp)
hm = mcrfpy.HeightMap((N, N))
hm.fill(0.2)
hm.add_noise(mcrfpy.NoiseSource(dimensions=2, seed=7), world_size=(8.0, 8.0), scale=0.3)
vp.build_terrain(layer_name="terrain", heightmap=hm, y_scale=12.0, cell_size=1.0)
scene.activate()
win = mcrfpy.Window.get()
win.framerate_limit = 0
win.vsync = False

rows = []
st = {"s": 0, "phase": "warmup", "f0": 0, "last": -1, "t0": 0.0, "ft": [], "m": None, "k": 0}


def set_cam(scen, k):
    if scen == "pan":
        a = k * 0.03
        cx = N / 2 + math.sin(a) * N * 0.3
        vp.camera_pos = (cx, 25.0, 10.0 + 40 * (1 + math.sin(a * 0.5)))
        vp.camera_target = (cx + 40 * math.cos(a), 0.0, 90.0 + 40 * (1 + math.sin(a * 0.5)))
    else:
        vp.camera_pos = (N / 2, 25.0, 10.0)
        vp.camera_target = (N / 2, 0.0, 90.0)


def tick(timer, rt):
    m = mcrfpy.get_metrics()
    f = m["current_frame"]
    if f == st["last"]:
        return
    st["last"] = f
    scen = SCEN[st["s"]]
    st["k"] += 1
    set_cam(scen, st["k"])
    if st["phase"] == "warmup":
        if f - st["f0"] >= WARMUP:
            st.update(phase="measure", f0=f, t0=time.perf_counter(), ft=[], vis=[], dr=[], cull=[])
        return
    st["ft"].append(m["frame_time"]); st["vis"].append(m.get("mesh_chunks_visible", 0))
    st["dr"].append(m.get("mesh_terrain_draws", 0)); st["cull"].append(m.get("mesh_chunks_culled", 0))
    n = f - st["f0"]
    if n >= FRAMES:
        wall = (time.perf_counter() - st["t0"]) * 1000.0 / n
        row = {"scenario": scen, "n": N, "wall_ms_per_frame": round(wall, 3),
               "engine_frame_time_ms_median": round(statistics.median(st["ft"]), 3),
               "chunks_total": m.get("mesh_chunks_total", 0),
               "chunks_visible_median": statistics.median(st["vis"]),
               "chunks_culled_median": statistics.median(st["cull"]),
               "terrain_draws_median": statistics.median(st["dr"]),
               "draw_calls_metric": m["draw_calls"]}
        print("ROW " + json.dumps(row)); sys.stdout.flush()
        rows.append(row)
        st["s"] += 1
        if st["s"] >= len(SCEN):
            print("RESULT " + json.dumps(rows)); sys.stdout.flush()
            sys.exit(0)
        st.update(phase="warmup", f0=f)


bench_timer = mcrfpy.Timer("bench", tick, 1)
