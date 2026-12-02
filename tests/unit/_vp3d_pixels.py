"""Shared helpers for the Viewport3D pixel tests (not a test itself)."""
import os
import sys
import tempfile

import mcrfpy
from mcrfpy import automation

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "regression"))
import _png  # noqa: E402

W, H = 160, 120
_tmp = tempfile.mkdtemp(prefix="mcrf_vp3d_px_")
_n = [0]


def make_viewport(name, cam_pos, cam_target, **kw):
    scene = mcrfpy.Scene(name)
    vp = mcrfpy.Viewport3D(pos=(0, 0), size=(W, H), render_resolution=(W, H), fov=60.0,
                           camera_pos=cam_pos, camera_target=cam_target,
                           bg_color=mcrfpy.Color(0, 0, 0), **kw)
    vp.enable_vertex_snap = False
    vp.enable_dither = False
    vp.enable_affine = False
    vp.enable_fog = False
    scene.children.append(vp)
    scene.activate()
    return vp


def shot():
    """Screenshot; return (w, h, channels, pixel bytes) cropped to the viewport."""
    path = os.path.join(_tmp, "s%d.png" % _n[0])
    _n[0] += 1
    assert automation.screenshot(path) is True
    return _png.read_png(path, W, H)


def px(img, x, y):
    w, h, ch, data = img
    i = (y * w + x) * ch
    return tuple(data[i:i + 3])


def lit(c, thresh=40):
    return max(c) > thresh


def mask_bbox(img, thresh=40):
    """Bounding box (x0, y0, x1, y1) of non-black pixels, or None; plus the mask set."""
    w, h, ch, data = img
    pts = [(x, y) for y in range(H) for x in range(W) if max(px(img, x, y)) > thresh]
    if not pts:
        return None, pts
    xs = [p[0] for p in pts]
    ys = [p[1] for p in pts]
    return (min(xs), min(ys), max(xs), max(ys)), pts


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        sys.exit(1)
