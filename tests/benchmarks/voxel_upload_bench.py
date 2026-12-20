"""Benchmark (#619): voxel layer GPU uploads and frame time.

Before #619 every visible VoxelGrid was re-uploaded (a full glBufferData into one shared
VBO) on every frame. Now each grid owns a vertex buffer that is uploaded only when its
mesh was rebuilt. This measures whole frames, windowed (step() never draws), frame-rate
limit off, on one fixed scene: GRIDS voxel grids of SIZE^3 cells holding a sphere each, in
two scenarios:

  moving   every grid's offset/rotation changes each frame, voxels never edited
           (the vehicles of the issue: no upload is needed at all)
  editing  as above, and one voxel of ONE grid is edited each frame
           (one grid re-meshes and re-uploads, the others must not)

Per scenario it reports wall ms/frame, the engine's frame_time, and from get_metrics()
the voxel uploads and bytes per frame (voxel_uploads / voxel_upload_bytes are cumulative,
so these are deltas over the measured frames). Byte counts do not depend on machine load;
frame times do.

Run windowed, on a private display:
  cd build && ALSOFT_DRIVERS=null SDL_AUDIO_DRIVER=dummy LIBGL_ALWAYS_SOFTWARE=1 \\
      xvfb-run -a -s "-screen 0 1280x1024x24 -noreset" \\
      ./mcrogueface --exec ../tests/benchmarks/voxel_upload_bench.py
VOXEL_BENCH_GRIDS (default 4), VOXEL_BENCH_SIZE (default 32) and VOXEL_BENCH_FRAMES
(default 200) change the scene. Prints one line per scenario and a final "RESULT {json}".
Exits 0.
"""
import json
import os
import sys
import time

import mcrfpy

GRIDS = int(os.environ.get("VOXEL_BENCH_GRIDS", "4"))
SIZE = int(os.environ.get("VOXEL_BENCH_SIZE", "32"))
FRAMES = int(os.environ.get("VOXEL_BENCH_FRAMES", "200"))
WARMUP = 20
SCENARIOS = ["moving", "editing"]

if mcrfpy.config.headless:
    print("voxel_upload_bench: run windowed (no --headless): step() never draws")
    sys.exit(0)

scene = mcrfpy.Scene("voxel_upload_bench")
span = GRIDS * SIZE * 1.5
vp = mcrfpy.Viewport3D(pos=(0, 0), size=(1024, 768), render_resolution=(640, 480), fov=60.0,
                       camera_pos=(span / 2, SIZE * 1.5, -SIZE * 2.0),
                       camera_target=(span / 2, SIZE / 2, SIZE / 2),
                       bg_color=mcrfpy.Color(20, 24, 40))
scene.children.append(vp)

grids = []
for i in range(GRIDS):
    vg = mcrfpy.VoxelGrid((SIZE, SIZE, SIZE), cell_size=1.0)
    m = vg.add_material("m", mcrfpy.Color(200, 60 + (20 * i) % 180, 50))
    vg.fill_sphere((SIZE // 2, SIZE // 2, SIZE // 2), SIZE // 2 - 1, m)
    vg.offset = (i * SIZE * 1.5, 0.0, 0.0)
    vp.add_voxel_layer(vg)
    grids.append((vg, m))
scene.activate()

win = mcrfpy.Window.get()
win.framerate_limit = 0
win.vsync = False

results = {"grids": GRIDS, "size": SIZE, "frames": FRAMES,
           "vertices_per_grid": None, "loadavg_start": os.getloadavg()[0]}
state = {"i": 0, "phase": "warmup", "f0": 0, "t0": 0.0, "ft": 0.0, "last": -1,
         "up0": 0, "by0": 0, "n": 0}


def animate(f):
    for i, (vg, m) in enumerate(grids):
        vg.offset = (i * SIZE * 1.5, 0.0, (f % 40) * 0.25)
        vg.rotation = (f * 3 + i * 20) % 360
    if SCENARIOS[state["i"]] == "editing":
        vg, m = grids[0]
        # toggle one voxel inside the sphere's surface shell: the mesh changes every frame
        vg.set(SIZE // 2, SIZE - 2, SIZE // 2, 0 if f % 2 else m)


def tick(timer, rt):
    # The timer may fire more than once per frame (catch-up): act once per new frame, and
    # count frames from the engine's own counter, never from timer calls.
    met = mcrfpy.get_metrics()
    f = met["current_frame"]
    if f == state["last"]:
        return
    state["last"] = f
    name = SCENARIOS[state["i"]]
    if state["phase"] == "warmup":
        animate(f)
        if f - state["f0"] >= WARMUP:
            state.update(phase="measure", f0=f, t0=time.perf_counter(), ft=0.0,
                         up0=met["voxel_uploads"], by0=met["voxel_upload_bytes"])
        return
    state["ft"] += met["frame_time"]
    n = f - state["f0"]
    if n >= FRAMES:
        wall = (time.perf_counter() - state["t0"]) * 1000.0 / n
        results["vertices_per_grid"] = grids[-1][0].vertex_count
        results[name] = {
            "wall_ms_per_frame": round(wall, 3),
            "engine_frame_time_ms": round(state["ft"] / n, 3),
            "uploads_per_frame": round((met["voxel_uploads"] - state["up0"]) / n, 3),
            "upload_bytes_per_frame": round((met["voxel_upload_bytes"] - state["by0"]) / n, 1),
        }
        r = results[name]
        print("%-8s wall %.3f ms/frame  engine frame_time %.3f ms  uploads/frame %.3f  bytes/frame %.1f"
              % (name, r["wall_ms_per_frame"], r["engine_frame_time_ms"],
                 r["uploads_per_frame"], r["upload_bytes_per_frame"]))
        sys.stdout.flush()
        state["i"] += 1
        if state["i"] >= len(SCENARIOS):
            results["loadavg_end"] = os.getloadavg()[0]
            print("RESULT " + json.dumps(results))
            sys.stdout.flush()
            sys.exit(0)
        state.update(phase="warmup", f0=f)
        return
    animate(f)


bench_timer = mcrfpy.Timer("bench", tick, 1)
