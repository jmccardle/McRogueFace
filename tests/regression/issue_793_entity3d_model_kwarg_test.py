"""Regression test for #793: Entity3D(model=) raised TypeError.

The model is what an entity draws (since #655 a model-less Entity3D draws nothing), so the
constructor takes it: a Model3D or None, else TypeError, checked as the model setter checks
it and before anything is attached. An entity made with model= draws exactly the pixels of
one given the same model by the setter.
"""
import os
import sys

import mcrfpy

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "unit"))
from _vp3d_pixels import make_viewport, shot, px, check, W, H  # noqa: E402

BG = (40, 60, 90)
FLAT = dict(light_color=(0, 0, 0), ambient_color=(255, 255, 255))
cube = mcrfpy.Model3D.cube(1.0)

# 1. The keyword: a Model3D is kept (the same object), None and absent mean no model.
e = mcrfpy.Entity3D(scale=(1, 2, 1), color="red", model=cube)
check(e.model is cube, "Entity3D(model=cube).model is cube")
check(mcrfpy.Entity3D(model=None).model is None, "model=None: no model")
check(mcrfpy.Entity3D().model is None, "no model= : no model")

# 2. A wrong type raises TypeError with the setter's message, and attaches nothing.
vp = make_viewport("e793", (0.0, 0.0, 8.0), (0.0, 0.0, 0.0), **FLAT)
vp.bg_color = BG
for bad in ("cube", 3, mcrfpy.Entity3D()):
    try:
        mcrfpy.Entity3D(model=bad, viewport=vp)
    except TypeError as err:
        check(str(err) == "model must be a Model3D or None", f"model={bad!r}: the setter's message ({err})")
    else:
        check(False, f"model={bad!r} raised nothing")
check(len(vp.entities) == 0, "a refused model attaches nothing to viewport=")


# 3. Pixels: model= draws what the setter draws.
def off_bg(img):
    return [(x, y, px(img, x, y)) for y in range(H) for x in range(W) if px(img, x, y) != BG]


a = mcrfpy.Entity3D(color=(255, 0, 0), model=cube, viewport=vp)
img_kwarg = off_bg(shot())
check(img_kwarg, "an entity made with model= draws")
vp.entities.remove(a)
check(not off_bg(shot()), "removed, nothing draws")
b = mcrfpy.Entity3D(color=(255, 0, 0))
b.model = cube
vp.entities.append(b)
check(off_bg(shot()) == img_kwarg, "model= and the setter draw the same pixels")

print("PASS")
sys.exit(0)
