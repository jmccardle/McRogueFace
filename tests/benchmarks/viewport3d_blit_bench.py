"""Benchmark (#612): Viewport3D frame time vs render_resolution.

The viewport draws its 3D scene into an FBO, then onto the target. Before #612 that blit
read the FBO back to the CPU every frame (glReadPixels), flipped it row by row and
re-uploaded it to an sf::Texture; the cost grows with render_resolution. This measures
whole frames, windowed (step() never draws, and a screenshot would mostly measure PNG
encoding), with the frame-rate limit off, on one fixed scene (terrain, voxel blocks,
billboards) in a full-window 1024x768 viewport, at render resolutions 320x240, 640x480
and 1024x768.

Run windowed, on a private display:
  cd build && ALSOFT_DRIVERS=null SDL_AUDIO_DRIVER=dummy xvfb-run -a -s "-screen 0 1280x1024x24 -noreset" \\
      ./mcrogueface --exec ../tests/benchmarks/viewport3d_blit_bench.py
VP3D_BENCH_SCENE=empty draws the same viewport with nothing in it (bg clear only), which
isolates the per-frame cost of getting the 3D frame onto the target (the #612 blit).
Prints one line per resolution and a final "RESULT {json}". Under Xvfb the GL renderer is
Mesa llvmpipe (software): a fair stand-in for a weak GPU. Exits 0.
"""
import json
import os
import sys
import time

import mcrfpy

RESOLUTIONS = [(320, 240), (640, 480), (1024, 768)]
WARMUP = 20
FRAMES = 150

if mcrfpy.config.headless:
    print("viewport3d_blit_bench: run windowed (no --headless): step() never draws")
    sys.exit(0)

scene = mcrfpy.Scene("vp3d_bench")
vp = mcrfpy.Viewport3D(pos=(0, 0), size=(1024, 768), render_resolution=RESOLUTIONS[0], fov=60.0,
                       camera_pos=(32.0, 18.0, -4.0), camera_target=(32.0, 0.0, 30.0),
                       bg_color=mcrfpy.Color(135, 190, 235), enable_fog=True,
                       fog_color=mcrfpy.Color(135, 190, 235), fog_near=40.0, fog_far=90.0)
scene.children.append(vp)
EMPTY = os.environ.get("VP3D_BENCH_SCENE") == "empty"
N = 64
hm = mcrfpy.HeightMap((N, N))
hm.fill(0.2)
hm.add_noise(mcrfpy.NoiseSource(dimensions=2, seed=7), world_size=(4.0, 4.0), scale=0.3)
if not EMPTY:
    vp.build_terrain(layer_name="terrain", heightmap=hm, y_scale=6.0, cell_size=1.0)
for i in range(0 if EMPTY else 6):
    vg = mcrfpy.VoxelGrid((4, 6, 4), cell_size=1.0)
    m = vg.add_material("m", mcrfpy.Color(200, 60 + 20 * i, 50))
    vg.fill_box((0, 0, 0), (3, 5, 3), m)
    vg.offset = (10.0 + 8 * i, 2.0, 20.0 + 3 * i)
    vp.add_voxel_layer(vg)
yellow = bytes([255, 230, 0, 255]) * (16 * 16)
tex = mcrfpy.Texture.from_bytes(yellow, 16, 16, 16, 16)
for i in range(0 if EMPTY else 40):
    vp.add_billboard(mcrfpy.Billboard(texture=tex, sprite_index=0,
                                      pos=(4.0 + (i * 13) % 56, 3.0, 8.0 + (i * 7) % 50), scale=2.0))
scene.activate()

win = mcrfpy.Window.get()
win.framerate_limit = 0
win.vsync = False

results = {}
state = {"i": 0, "phase": "warmup", "f0": 0, "t0": 0.0, "ft": 0.0, "last": -1}


def frame():
    return mcrfpy.get_metrics()["current_frame"]


def tick(timer, rt):
    # The timer may fire more than once per frame (catch-up): act once per new frame, and
    # count frames from the engine's own counter, never from timer calls.
    f = frame()
    if f == state["last"]:
        return
    state["last"] = f
    res = RESOLUTIONS[state["i"]]
    if state["phase"] == "warmup":
        if f - state["f0"] >= WARMUP:
            state.update(phase="measure", f0=f, t0=time.perf_counter(), ft=0.0)
        return
    state["ft"] += mcrfpy.get_metrics()["frame_time"]
    n = f - state["f0"]
    if n >= FRAMES:
        wall = (time.perf_counter() - state["t0"]) * 1000.0 / n
        key = "%dx%d" % res
        results[key] = {"wall_ms_per_frame": round(wall, 3),
                        "engine_frame_time_ms": round(state["ft"] / n, 3)}
        print("%-10s wall %.3f ms/frame  engine frame_time %.3f ms" % (key, wall, state["ft"] / n))
        sys.stdout.flush()
        state["i"] += 1
        if state["i"] >= len(RESOLUTIONS):
            results["scene"] = "empty" if EMPTY else "full"
            print("RESULT " + json.dumps(results))
            sys.stdout.flush()
            sys.exit(0)
        vp.render_resolution = RESOLUTIONS[state["i"]]
        state.update(phase="warmup", f0=f)


bench_timer = mcrfpy.Timer("bench", tick, 1)
