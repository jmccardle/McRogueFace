"""#585 follow-up: a Model3D built on a background thread (under mcrfpy.lock()) draws.

Model3D used to create its GPU buffers when built. GL calls on a thread that does not have
the context current do nothing, so a model built on a background thread had no buffers and
the next draw segfaulted. Meshes are now uploaded at their first draw, on the render thread;
building a model needs no GL at all (so it also works with no display, #451), and its
vertex/triangle counts are known before the upload.

Needs 3D capture in automation.screenshot() (#585 / #606).
"""
import os
import sys
import threading

import mcrfpy

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "unit"))
from _vp3d_pixels import make_viewport, shot, px, check  # noqa: E402

FLAT = dict(light_color=(0, 0, 0), ambient_color=(255, 255, 255))
vp = make_viewport("bg_thread", (0, 0, 6), (0, 0, 0), **FLAT)
vp.add_layer("empty")
check(max(px(shot(), 80, 60)) < 20, "empty viewport is black")

built = {}


def work():
    with mcrfpy.lock():
        m = mcrfpy.Model3D.cube(2.0)
        built["counts"] = (m.vertex_count, m.triangle_count)
        vp.add_mesh("c", m, (0, 0, 0), scale=1.0)
        s = mcrfpy.Model3D.sphere(0.5)
        built["sphere"] = s.vertex_count
        vp.add_mesh("s", s, (2.0, 0, 0))


t = threading.Thread(target=work)
t.start()
while t.is_alive():
    mcrfpy.step(0.016)
t.join()

check(built.get("counts") == (24, 12), f"cube counts known before its first draw: {built.get('counts')}")
check(built.get("sphere", 0) > 0, f"sphere vertex count known before its first draw: {built.get('sphere')}")
c = px(shot(), 80, 60)
check(min(c) > 200, f"cube built on a background thread draws: {c}")
c = px(shot(), 80, 60)
check(min(c) > 200, f"and keeps drawing: {c}")
print("PASS")
sys.exit(0)
