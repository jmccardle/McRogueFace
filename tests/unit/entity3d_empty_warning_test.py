"""#794: the entity pass reports, once per process, a visible Entity3D with no model and no
children that it draws (a model-less leaf is an invisible group node since #655).

Each case runs in a child process (the warning is once per process) and its stderr is read.
Camera at (0, 0, 10) looking at the origin.
"""
import os
import subprocess
import sys

import mcrfpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _vp3d_pixels import make_viewport, shot, check  # noqa: E402

MARK = "no model and no children"
CASE = os.environ.get("MCRF_794_CASE")


def view():
    return make_viewport("sc", (0, 0, 10), (0, 0, 0))


def place(e, x=0.0):
    e.world_x, e.world_y, e.world_z = x, 0.0, 0.0
    return e


if CASE:
    vp = view()
    E = mcrfpy.Entity3D
    cube = mcrfpy.Model3D.cube()
    if CASE == "leaf":                       # warns
        e = E(); e.name = "lamp"
        vp.entities.append(e)
        e.world_x, e.world_y, e.world_z = 1.5, 0.0, -2.0   # after the append: it places it
    elif CASE == "leaf_unnamed_many":        # warns once for all
        for i in range(5):
            vp.entities.append(place(E(), -2.0 + i))
    elif CASE == "parent":                   # a group node with a child: silent
        p = place(E())
        p.children.append(E(model=cube))
        vp.entities.append(p)
    elif CASE == "model":
        vp.entities.append(place(E(model=cube)))
    elif CASE == "invisible":
        e = place(E()); e.visible = False
        vp.entities.append(e)
    elif CASE == "invisible_parent":
        p = place(E(model=cube)); p.visible = False
        p.children.append(E())
        vp.entities.append(p)
    elif CASE == "model_before_draw":        # given a model after construction, before a draw
        e = place(E()); vp.entities.append(e); e.model = cube
    elif CASE == "children_before_draw":
        e = place(E()); vp.entities.append(e); e.children.append(E(model=cube))
    elif CASE == "never_drawn":              # no frame is rendered
        vp.entities.append(place(E()))
        sys.exit(0)
    elif CASE == "culled":                   # behind the camera: not drawn, not reported ...
        e = E(); e.name = "far"
        vp.entities.append(e)
        place(e); e.world_z = 50.0
        shot()
        print("MID")
        e.world_z = 0.0                      # ... until it comes into view
    elif CASE == "culled_only":
        e = E()
        vp.entities.append(e)
        place(e); e.world_z = 50.0
    shot()
    shot()
    sys.exit(0)


def run(case):
    return subprocess.run([sys.executable, "--headless", "--exec", os.path.abspath(__file__)],
                          env=dict(os.environ, MCRF_794_CASE=case),
                          capture_output=True, text=True)


for case, expect in (("leaf", 1), ("leaf_unnamed_many", 1), ("parent", 0), ("model", 0),
                     ("invisible", 0), ("invisible_parent", 0), ("model_before_draw", 0),
                     ("children_before_draw", 0), ("never_drawn", 0), ("culled", 1), ("culled_only", 0)):
    out = run(case)
    check(out.returncode == 0, "%s: child rc=%d: %s" % (case, out.returncode, out.stderr[-300:]))
    check(out.stderr.count(MARK) == expect,
          "%s: expected %d report(s), got %d: %r" % (case, expect, out.stderr.count(MARK),
                                                    out.stderr[-300:]))

msg = run("leaf").stderr
check("Model3D.cube()" in msg and "add children" in msg, "says what to do: %r" % msg)
check('"lamp"' in msg and "world (1.5, 0, -2)" in msg, "names the entity and its position: %r" % msg)

# Culled: the report waits for the frame that draws it (it is tested by its origin).
out = run("culled")
check(out.stdout.count("MID") == 1 and out.stderr.count(MARK) == 1, "culled then in view: reported once")

print("PASS")
sys.exit(0)
