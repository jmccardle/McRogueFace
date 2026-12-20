"""Benchmark: whole-scene render cost for the scenes draw batching touches (#755 S8).

Four scenes, each drawn N times with `mcrfpy.window.screenshot()` (raw bytes: one full render
of the scene plus a readback, no PNG encode; step() never draws):
  entities  a GridView with 2000 entities (sprite quads of one texture)
  fog       a 120x90 grid seen from a perspective entity: the fog overlay is one quad per cell
  text      400 Captions in two sizes (glyph quads on one page per size)
  shader    150 Sprites, each with a user Shader (one draw and one uniform snapshot apiece)

Usage (a display is needed: xvfb-run):
  ./mcrogueface --headless --exec ../tests/benchmarks/render_batch_bench.py
Environment: MCRF_BENCH_SCENES (comma-separated names; default all), MCRF_BENCH_FRAMES
(default 120), MCRF_BENCH_WARMUP (default 10).
Prints one line per scene: `scene=<name> frames=<n> mean_ms=<x> median_ms=<y>`.
"""
import os
import statistics
import sys
import time

import mcrfpy

FRAMES = int(os.environ.get("MCRF_BENCH_FRAMES", "120"))
WARMUP = int(os.environ.get("MCRF_BENCH_WARMUP", "10"))
TEX = mcrfpy.default_texture


def scene_entities():
    s = mcrfpy.Scene("bench_entities")
    g = mcrfpy.Grid(grid_size=(64, 48), texture=TEX, pos=(0, 0), size=(1024, 768))
    for y in range(48):
        for x in range(64):
            g.at(x, y).tilesprite = 48
    for i in range(2000):
        e = mcrfpy.Entity(grid_pos=(i % 64, (i // 64) % 48), texture=TEX, sprite_index=84 + (i % 8))
        g.entities.append(e)
    s.children.append(g)
    return s


def scene_fog():
    s = mcrfpy.Scene("bench_fog")
    g = mcrfpy.Grid(grid_size=(120, 90), texture=TEX, pos=(0, 0), size=(1024, 768))
    for y in range(90):
        for x in range(120):
            c = g.at(x, y)
            wall = (x % 9 == 0 and y % 5 != 0) or x in (0, 119) or y in (0, 89)
            c.tilesprite = 1 if wall else 48
            c.transparent = not wall
            c.walkable = not wall
    p = mcrfpy.Entity(grid_pos=(60, 45), texture=TEX, sprite_index=84)
    g.entities.append(p)
    g.perspective = p
    g.fov_radius = 20
    s.children.append(g)
    return s


def scene_text():
    s = mcrfpy.Scene("bench_text")
    words = ["alpha", "beta", "gamma", "delta", "epsilon", "zeta", "eta", "theta"]
    for i in range(400):
        c = mcrfpy.Caption(text=f"{words[i % 8]} {i} {words[(i * 3) % 8]}",
                           pos=((i % 8) * 128, (i // 8) * 15))
        c.font_size = 12 if i < 300 else 16   # two sizes (two glyph pages), in blocks
        s.children.append(c)
    return s


SHADER = """
uniform sampler2D texture;
uniform float intensity;
void main() {
    vec4 c = texture2D(texture, gl_TexCoord[0].xy) * gl_Color;
    gl_FragColor = vec4(c.rgb * intensity, c.a);
}
"""


def scene_shader():
    s = mcrfpy.Scene("bench_shader")
    sh = mcrfpy.Shader(SHADER)
    for i in range(150):
        sp = mcrfpy.Sprite(pos=((i % 15) * 64, (i // 15) * 64), texture=TEX, sprite_index=i % 100,
                           scale=3.0)
        sp.shader = sh
        sp.uniforms["intensity"] = 0.5 + (i % 5) * 0.1
        s.children.append(sp)
    return s


SCENES = {"entities": scene_entities, "fog": scene_fog, "text": scene_text, "shader": scene_shader}


def bench(name):
    mcrfpy.current_scene = SCENES[name]()
    for _ in range(WARMUP):
        mcrfpy.step(0.016)
        mcrfpy.window.screenshot()
    times = []
    for _ in range(FRAMES):
        mcrfpy.step(0.016)
        t0 = time.perf_counter()
        mcrfpy.window.screenshot()
        times.append((time.perf_counter() - t0) * 1000.0)
    print(f"scene={name} frames={FRAMES} mean_ms={statistics.mean(times):.3f} "
          f"median_ms={statistics.median(times):.3f}", flush=True)


names = [n for n in os.environ.get("MCRF_BENCH_SCENES", "").split(",") if n] or list(SCENES)
for n in names:
    bench(n)
sys.exit(0)
