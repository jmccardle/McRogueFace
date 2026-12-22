"""The null backend builds, runs Python with no display, and refuses to draw (#755 S12).

`make null` builds build-null/mcrogueface with -DMCRF_BACKEND=null: src/backend/null/'s device
(no rasterizer), platform (no window system) and audio (no device, no decoder), and no SDL,
GL or X11. run_tests.py skips this test when there is no such build (an external input);
`make null-test` builds it and runs this file.

Checks, with DISPLAY and WAYLAND_DISPLAY removed from the environment:
  1. the binary links no SDL, GL or X11 library (DT_NEEDED)
  2. non-rendering Python works: scenes, frames, caption measurement, textures (file,
     from_bytes, composite, from_font), grids and entities, timers and animations on step(),
     a procedural SoundBuffer
  3. everything that draws or reads pixels raises RuntimeError naming the missing rasterizer,
     and the run goes on: automation.screenshot(), Sprite(snapshot=), a scene transition,
     Shader(); an audio file raises (no decoder); Tray() raises (no window system, #732)
  4. whole runs that must draw fail with exit status 1 and a one-line reason, never a crash:
     no --headless (no window system), --headless --run-forever (the frame loop draws),
     --screenshot
Runs under the default engine (run_tests.py) or plain python3 (`make null-test`).
"""
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ENGINE = ROOT / "build-null" / "mcrogueface"
NO_RASTERIZER = "this build has no rasterizer"


def fail(msg):
    print("FAIL: " + msg)
    sys.exit(1)


if not ENGINE.is_file():
    fail("%s not found: run `make null` (run_tests.py lists this as an external input)" % ENGINE)

ENV = {k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY")}


def run(args, script=None, timeout=60):
    """Run the null engine in build-null/ (its assets/ and lib/), optionally with a script."""
    with tempfile.TemporaryDirectory() as tmp:
        cmd = [str(ENGINE)] + args
        if script is not None:
            path = Path(tmp) / "probe.py"
            path.write_text(script)
            cmd = [a.replace("{script}", str(path)) for a in cmd]
        proc = subprocess.run(cmd, cwd=str(ENGINE.parent), env=ENV, capture_output=True,
                              text=True, timeout=timeout)
    return proc


# 1. No graphics, window or audio library.
readelf = subprocess.run(["readelf", "-d", str(ENGINE)], capture_output=True, text=True, timeout=60)
needed = re.findall(r"\(NEEDED\)\s+Shared library: \[([^\]]+)\]", readelf.stdout)
if not needed:
    fail("readelf found no DT_NEEDED in %s: %s" % (ENGINE, readelf.stderr))
banned = [n for n in needed if re.match(r"lib(GL|EGL|X11|Xrandr|Xcursor|SDL)", n)]
if banned:
    fail("the null build links %s (DT_NEEDED: %s)" % (banned, needed))
print("  ok: DT_NEEDED is %s" % ", ".join(needed))

# 2 and 3, in one engine.
PROBE = r'''
import mcrfpy, sys
from mcrfpy import automation

def expect_raise(what, fn, needle):
    try:
        fn()
    except RuntimeError as e:
        if needle not in str(e):
            print("FAIL: %s raised without saying why (%r)" % (what, str(e))); sys.exit(1)
        print("  ok: %s raised: %s" % (what, e))
        return
    print("FAIL: %s did not raise" % what); sys.exit(1)

scene = mcrfpy.Scene("null_probe")
mcrfpy.current_scene = scene
frame = mcrfpy.Frame(pos=(10, 10), size=(120, 80), fill_color=(40, 40, 80))
scene.children.append(frame)
cap = mcrfpy.Caption(text="Hello, null", pos=(4, 4))
frame.children.append(cap)
assert cap.w > 0 and cap.h > 0, (cap.w, cap.h)   # engine text measures with no GPU

tex = mcrfpy.Texture("assets/kenney_tinydungeon.png", 16, 16)
gen = mcrfpy.Texture.from_bytes(bytes([255, 0, 0, 255]) * 64, 8, 8, 8, 8)
comp = mcrfpy.Texture.composite([gen, gen], 8, 8)
atlas = mcrfpy.Texture.from_font(mcrfpy.Font("assets/McRogueFaceMono-Regular.ttf"), 16)
assert tex.sprite_count > 0 and atlas.sprite_count > 0

grid = mcrfpy.Grid(grid_size=(12, 8), pos=(0, 100), size=(192, 128), texture=tex)
scene.children.append(grid)
grid.at(3, 3).walkable = False
hero = mcrfpy.Entity((1, 1), grid=grid)
hero.cell_pos = (2, 1)
assert (hero.cell_pos.x, hero.cell_pos.y) == (2, 1)

vp = mcrfpy.Viewport3D(pos=(200, 0), size=(64, 64))   # 3D objects exist; only drawing needs GL
scene.children.append(vp)

fired = []
mcrfpy.Timer("tick", lambda t, ms: fired.append(ms), 10)
frame.animate("x", 60.0, 0.05)
for _ in range(10):
    mcrfpy.step(0.016)
assert fired, "the timer never fired"
assert abs(frame.x - 60.0) < 1e-3, frame.x

blip = mcrfpy.SoundBuffer.tone(440, 0.25, "sine")   # samples, not a file: plays silently
assert abs(blip.duration - 0.25) < 0.01, blip.duration
mcrfpy.Sound(blip).play()
print("  ok: non-rendering Python (scene, caption %gx%g, textures, grid, entity, timer, "
      "animation, a Viewport3D, a tone)" % (cap.w, cap.h))

expect_raise("automation.screenshot()", lambda: automation.screenshot("never.png"), "NO_RASTERIZER")
expect_raise("Sprite(snapshot=)", lambda: mcrfpy.Sprite(snapshot=frame), "NO_RASTERIZER")
other = mcrfpy.Scene("null_probe_2")
expect_raise("a scene transition",
             lambda: other.activate(transition=mcrfpy.Transition.FADE, duration=0.5), "NO_RASTERIZER")
expect_raise("Shader()", lambda: mcrfpy.Shader("void main() { mcrf_out = vec4(1.0); }"),
             "no rasterizer")
expect_raise("Sound(file)", lambda: mcrfpy.Sound("assets/sfx/splat1.ogg"), "Failed to load")
expect_raise("Tray()", lambda: mcrfpy.Tray(icon="assets/kenney_tinydungeon.png"),
             "null backend")   # #732 S4a: no window system, so no tray
mcrfpy.step(0.016)   # the engine carries on

# #732 S1: mcrfpy.capabilities on the null build
caps = mcrfpy.capabilities
assert caps.backend == "null" and caps.platform == "linux", (caps.backend, caps.platform)
assert caps.video_driver is None and caps.renderer is None, (caps.video_driver, caps.renderer)
for name in ("rasterizer", "shaders", "render_targets", "audio_device"):
    assert getattr(caps, name) is False, name
    assert caps.why(name).startswith(name + " is not available: "), caps.why(name)
assert "null backend" in caps.why("rasterizer"), caps.why("rasterizer")
for name in ("window_transparent", "window_always_on_top", "window_position"):
    assert getattr(caps, name) is False and "headless" in caps.why(name), caps.why(name)
assert caps.threads and caps.processes
assert caps.tray is False and "null backend" in caps.why("tray"), caps.why("tray")   # #732 S4a
mcrfpy.window.always_on_top = True          # headless: stored, nothing raises (Q10)
assert mcrfpy.window.always_on_top is True
assert "rasterizer" in caps.report()
print("  ok: capabilities: %s" % caps.why("rasterizer"))
print("PROBE OK")
sys.exit(0)
'''.replace("NO_RASTERIZER", NO_RASTERIZER)

probe = run(["--headless", "--exec", "{script}"], PROBE)
sys.stdout.write(probe.stdout)
if probe.returncode != 0 or "PROBE OK" not in probe.stdout:
    fail("the probe failed (exit %d):\n%s" % (probe.returncode, probe.stderr[-3000:]))
if "no audio decoder" not in probe.stderr:
    fail("the audio file's failure did not warn that the build has no decoder:\n" + probe.stderr)
print("  ok: the missing audio decoder warned once")

# 4. Whole runs that must draw.
SCENE = 'import mcrfpy\nmcrfpy.current_scene = mcrfpy.Scene("s")\n'
cases = [
    ("no --headless", ["--exec", "{script}"], "no window system"),
    ("--headless --run-forever", ["--headless", "--run-forever", "--exec", "{script}"], NO_RASTERIZER),
    ("--screenshot", ["--headless", "--screenshot", "shot.png", "--exec", "{script}"], NO_RASTERIZER),
]
for name, args, needle in cases:
    p = run(args, SCENE, timeout=30)
    if p.returncode != 1:
        fail("%s: exit %d, expected 1 (a negative status is a crash):\n%s"
             % (name, p.returncode, p.stderr[-2000:]))
    if needle not in p.stderr:
        fail("%s: stderr does not say %r:\n%s" % (name, needle, p.stderr[-2000:]))
    print("  ok: %s exits 1: %s" % (name, [l for l in p.stderr.splitlines() if needle in l][0]))

# #732 S1: --capabilities runs on the null build, with no window system
p = run(["--capabilities"], timeout=30)
if (p.returncode != 0 or not re.search(r"^  backend +null$", p.stdout, re.M)
        or not re.search(r"^  window_borderless +no: this build has no window system", p.stdout, re.M)):
    fail("--capabilities on the null build (exit %d):\n%s\n%s" % (p.returncode, p.stdout, p.stderr[-2000:]))
print("  ok: --capabilities: %s" % [l.strip() for l in p.stdout.splitlines() if "window_borderless" in l][0])

print("PASS")
sys.exit(0)
