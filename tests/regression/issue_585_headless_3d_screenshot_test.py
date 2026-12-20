"""#585 -- a Viewport3D renders its geometry on the --headless path.

Before the fix the headless engine never initialised GL, so every Viewport3D drew a
placeholder (bg_color fill + 1px white outline) and no geometry at all: the viewport rect
of a screenshot was entirely bg_color. Now GL is initialised for 3D on first need, on the
render target's context (headless that target is created then, #451), and the screenshot
shows terrain, voxels, an entity and a billboard, with the 2D drawn before and after the
viewport intact. The scene cases run in a child engine (_vp3d_capture_child.py), headless.

The #451 model is kept: with NO display, 3D work that creates no GL resource (building a
Viewport3D, its terrain and nav grid, pathfinding, building a Model3D -- its meshes are
uploaded at their first draw, not when built) still runs, and what does need GL raises
RuntimeError instead of silently drawing nothing: a screenshot.
"""
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _vp3d_capture_common as common  # noqa: E402

common.run_cases(windowed=False, cases=("basic", "twice", "clip", "cache"))

# --- no display at all ---
print("== headless, no display")
NO_DISPLAY_PROBE = r'''
import sys
import mcrfpy
from mcrfpy import automation
vp = mcrfpy.Viewport3D(pos=(0, 0), size=(320, 240))
hm = mcrfpy.HeightMap((8, 8)); hm.fill(0.2)
print("verts", vp.build_terrain(layer_name="t", heightmap=hm, y_scale=1.0, cell_size=1.0))
vp.set_grid_size(8, 8)
print("path", len(vp.find_path((0, 0), (5, 5))))
scene = mcrfpy.Scene("nd"); scene.children.append(vp)
m = mcrfpy.Model3D.cube(1.0)
print("cube", m.vertex_count, m.triangle_count)
for what, fn in (("screenshot", lambda: automation.screenshot("never.png")),):
    try:
        fn()
        print(what, "NO ERROR")
    except RuntimeError as e:
        print(what, "RuntimeError", "display" in str(e))
sys.exit(0)
'''
env = {k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY")}
env["ALSOFT_DRIVERS"] = "null"
env["SDL_AUDIO_DRIVER"] = "dummy"
try:
    r = subprocess.run([sys.executable, "--headless", "-c", NO_DISPLAY_PROBE], capture_output=True,
                       text=True, timeout=60, env=env, cwd=os.path.dirname(sys.executable))
    out = r.stdout
    print(out + r.stderr)
    common.check(r.returncode == 0, "no-display 3D script exits 0 (rc=%d)" % r.returncode)
    common.check("verts " in out and "path " in out, "no display: Viewport3D terrain + pathfinding run")
    common.check("cube 24 12" in out, "no display: Model3D.cube() builds; vertex/triangle counts before upload")
    common.check("screenshot RuntimeError True" in out, "no display: a screenshot raises RuntimeError")
except subprocess.TimeoutExpired:
    common.check(False, "no-display probe timed out")

common.finish()
