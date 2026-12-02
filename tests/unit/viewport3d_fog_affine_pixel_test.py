"""enable_fog and enable_affine change the picture.

1. enable_fog = False: no fog contribution at any distance (it used to be stored and ignored:
   the shader always fogged). A green cube 60 units away, fog colour magenta, fog_far 50:
   fog off -> pure green; fog on -> fully fogged magenta.
2. enable_affine: a textured quad tilted away from the camera, top half red, bottom half blue.
   Perspective-correct mapping (enable_affine = False) puts the texture's midline where the
   quad's 3D midline projects: the quad is centred on the camera axis, so screen row 60.
   PS1 affine mapping interpolates in screen space, which moves the boundary several rows.

Needs 3D capture in automation.screenshot() (#585 / #606).
"""
import os
import sys

import mcrfpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _vp3d_pixels import make_viewport, shot, px, check  # noqa: E402

FLAT = dict(light_color=(0, 0, 0), ambient_color=(255, 255, 255))

# 1. fog
vp = make_viewport("fog_px", (0, 0, 0), (0, 0, 60), **FLAT)   # make_viewport: enable_fog False
vp.fog_color = (255, 0, 255)
vp.fog_near = 10.0
vp.fog_far = 50.0
vp.add_mesh("a", mcrfpy.Model3D.cube(1.0), (0, 0, 60), scale=10.0, color=(0, 255, 0))
c = px(shot(), 80, 60)
check(c == (0, 255, 0), f"enable_fog False: far cube is unfogged green: {c}")
vp.enable_fog = True
c = px(shot(), 80, 60)
check(c == (255, 0, 255), f"enable_fog True: far cube is fully fogged magenta: {c}")
vp.enable_fog = False
c = px(shot(), 80, 60)
check(c == (0, 255, 0), f"enable_fog back off: green again: {c}")


# 2. affine
def half_and_half():
    data = bytearray()
    for y in range(16):
        for x in range(16):
            data += bytes((255, 0, 0, 255)) if y < 8 else bytes((0, 0, 255, 255))
    return mcrfpy.Texture.from_bytes(bytes(data), 16, 16, 16, 16)


def boundary_row(img, col=80):
    """First row, scanning down column `col`, where red gives way to blue."""
    prev = None
    for y in range(120):
        r, g, b = px(img, col, y)
        kind = "red" if r > 128 and b < 64 else "blue" if b > 128 and r < 64 else None
        if prev == "red" and kind == "blue":
            return y
        if kind:
            prev = kind
    return None


vp2 = make_viewport("affine_px", (0, 0, 5), (0, 0, 0), **FLAT)
vp2.add_layer("empty")
bb = mcrfpy.Billboard(texture=half_and_half(), sprite_index=0, pos=(0, 0, 0), scale=4.0,
                      facing="fixed")
bb.phi = 1.05  # ~60 degrees: one edge comes toward the camera, the other recedes
vp2.add_billboard(bb)

vp2.enable_affine = False
persp = boundary_row(shot())
vp2.enable_affine = True
affine = boundary_row(shot())
check(persp is not None and abs(persp - 60) <= 1,
      f"enable_affine False: texture midline at the quad's projected midline (row {persp} ~ 60)")
check(affine is not None and abs(affine - 60) >= 4,
      f"enable_affine True: affine mapping moves the midline (row {affine}, perspective {persp})")
print("PASS")
sys.exit(0)
