"""Scenario driver for the 3D capture regression tests (#585, #606). Underscore: not a test.

Run by the engine, headless or windowed, with env CASE_3D (a case name) and OUT_3D (a
directory). Prints one line, "RESULT <repr of a dict>", then exits 0. The parent test
decides what is right; this file only builds the scene, shoots and measures.

The scene, in a 1024x768 window:
  * UNDER: a green Frame at (40, 40, 300, 300), drawn BEFORE the viewport, which covers its
    lower right part. An untextured draw just before the viewport is the #583 trigger.
  * the Viewport3D at VP = (200, 150, 512, 384), render_resolution 256x192, bg BG, no fog:
    terrain (build_terrain, green), a red VoxelGrid, an Entity3D, a yellow billboard.
    The entity is detected by difference (a shot with it hidden), not by colour: the
    placeholder cube ignores Entity3D.color today (a separate Entity3D bug).
  * OVER: a magenta Frame at (620, 450, 200, 200) and a Caption, drawn AFTER the viewport.

Cases:
  basic   -- shot right after setup
  twice   -- two shots in a row (the second is measured; both returned)
  clip    -- the viewport inside a clip_children Frame
  cache   -- the viewport inside a cache_subtree Frame
  after   -- windowed only: a shot, then normal frames; the WINDOW is read back from the X
             server (XGetImage, the same thing `import -window` does), not via the engine
"""
import ctypes
import ctypes.util
import os
import sys

import mcrfpy
from mcrfpy import automation

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _png  # noqa: E402

CASE = os.environ["CASE_3D"]
OUT = os.environ["OUT_3D"]
HEADLESS = mcrfpy.config.headless

BG = (20, 20, 20)
VP = (200, 150, 512, 384)
UNDER = (40, 40, 300, 300)
OVER = (620, 450, 200, 200)
GREEN, MAGENTA = (0, 200, 0), (255, 0, 255)


def build(container_kw=None):
    scene = mcrfpy.Scene("vp3d_capture")
    scene.children.append(mcrfpy.Frame(pos=UNDER[:2], size=UNDER[2:], fill_color=mcrfpy.Color(*GREEN)))

    vp = mcrfpy.Viewport3D(pos=(0, 0) if container_kw else VP[:2], size=VP[2:],
                           render_resolution=(256, 192), fov=60.0,
                           camera_pos=(16.0, 14.0, -6.0), camera_target=(16.0, 0.0, 14.0),
                           bg_color=mcrfpy.Color(*BG),
                           enable_vertex_snap=False, enable_affine=False, enable_dither=False,
                           enable_fog=False)
    if container_kw:
        holder = mcrfpy.Frame(pos=VP[:2], size=VP[2:], fill_color=mcrfpy.Color(0, 0, 0, 0),
                              **container_kw)
        holder.children.append(vp)
        scene.children.append(holder)
    else:
        scene.children.append(vp)

    # Terrain: a flat-ish green field.
    n = 32
    hm = mcrfpy.HeightMap((n, n))
    hm.fill(0.1)
    vp.build_terrain(layer_name="terrain", heightmap=hm, y_scale=2.0, cell_size=1.0)
    r, g, b = mcrfpy.HeightMap((n, n)), mcrfpy.HeightMap((n, n)), mcrfpy.HeightMap((n, n))
    r.fill(0.15)
    g.fill(0.75)
    b.fill(0.15)
    vp.apply_terrain_colors("terrain", r, g, b)

    # A red voxel block in the middle of the view.
    vg = mcrfpy.VoxelGrid((4, 4, 4), cell_size=1.0)
    red = vg.add_material("red", mcrfpy.Color(230, 20, 20))
    vg.fill_box((0, 0, 0), (3, 3, 3), red)
    vg.offset = (14.0, 0.2, 12.0)
    vp.add_voxel_layer(vg)

    # A blue entity cube to the left.
    vp.set_grid_size(n, n)
    ent = mcrfpy.Entity3D(pos=(10, 10), scale=3.0, color=mcrfpy.Color(30, 40, 230))
    ent.model = mcrfpy.Model3D.cube(1.0)  # #655: no model draws nothing
    vp.entities.append(ent)
    ENTITY.append(ent)

    # A yellow billboard to the right.
    yellow = bytes([255, 230, 0, 255]) * (16 * 16)
    tex = mcrfpy.Texture.from_bytes(yellow, 16, 16, 16, 16)
    vp.add_billboard(mcrfpy.Billboard(texture=tex, sprite_index=0, pos=(21.0, 2.5, 12.0), scale=4.0))

    scene.children.append(mcrfpy.Frame(pos=OVER[:2], size=OVER[2:], fill_color=mcrfpy.Color(*MAGENTA)))
    scene.children.append(mcrfpy.Caption(text="OVER", pos=(630, 600)))
    scene.activate()
    return scene


def classify(img, x0, y0):
    """Pixel classes inside the viewport rect, whose top left is (x0, y0) in img."""
    w, h, ch, px = img
    counts = dict(bg=0, red=0, yellow=0, green=0, other=0)
    for y in range(y0, y0 + VP[3]):
        row = y * w
        for x in range(x0, x0 + VP[2]):
            i = (row + x) * ch
            r, g, b = px[i], px[i + 1], px[i + 2]
            if (r, g, b) == BG:
                counts["bg"] += 1
            elif r > 120 and g < 90 and b < 90:
                counts["red"] += 1
            elif r > 150 and g > 130 and b < 80:
                counts["yellow"] += 1
            elif g > 80 and g > r + 40 and g > b + 40:
                counts["green"] += 1
            else:
                counts["other"] += 1
    return counts


def diff_count(a, b):
    """Pixels inside the viewport rect that differ between two screenshots."""
    w, h, ch, pa = a
    pb = b[3]
    n = 0
    for y in range(VP[1], VP[1] + VP[3]):
        for x in range(VP[0], VP[0] + VP[2]):
            i = (y * w + x) * ch
            if pa[i:i + 3] != pb[i:i + 3]:
                n += 1
    return n


def pixel(img, x, y):
    w, h, ch, px = img
    i = (y * w + x) * ch
    return tuple(px[i:i + 3])


def measure(img, ox=0, oy=0):
    """ox, oy: where the game's (0, 0) is in img (non-zero for a window read off the root)."""
    return dict(
        size=img[:2],
        vp=classify(img, VP[0] + ox, VP[1] + oy),
        under=pixel(img, UNDER[0] + 10 + ox, UNDER[1] + 10 + oy),            # visible part
        over=pixel(img, OVER[0] + 20 + ox, OVER[1] + 20 + oy),              # over the viewport
        outside=pixel(img, 900 + ox, 100 + oy),                             # window clear colour
    )


_n = [0]
ENTITY = []


def shot():
    path = os.path.join(OUT, "%s_%d.png" % (CASE, _n[0]))
    _n[0] += 1
    assert automation.screenshot(path) is True
    return _png.read_png(path)


def finish(**kv):
    print("RESULT " + repr(kv))
    sys.stdout.flush()
    sys.exit(0)


# ---------------------------------------------------------------------------------------
# X readback of the real window (windowed only), via libX11: XGetImage of the root window,
# with the game window located as the root's child of the window's size.
# ---------------------------------------------------------------------------------------
class XImage(ctypes.Structure):
    _fields_ = [("width", ctypes.c_int), ("height", ctypes.c_int)]


def x_window_capture():
    x11 = ctypes.CDLL(ctypes.util.find_library("X11"))
    x11.XOpenDisplay.restype = ctypes.c_void_p
    x11.XOpenDisplay.argtypes = [ctypes.c_char_p]
    x11.XDefaultRootWindow.restype = ctypes.c_ulong
    x11.XDefaultRootWindow.argtypes = [ctypes.c_void_p]
    x11.XQueryTree.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.POINTER(ctypes.c_ulong),
                               ctypes.POINTER(ctypes.c_ulong), ctypes.POINTER(ctypes.POINTER(ctypes.c_ulong)),
                               ctypes.POINTER(ctypes.c_uint)]
    x11.XGetGeometry.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.POINTER(ctypes.c_ulong),
                                 ctypes.POINTER(ctypes.c_int), ctypes.POINTER(ctypes.c_int),
                                 ctypes.POINTER(ctypes.c_uint), ctypes.POINTER(ctypes.c_uint),
                                 ctypes.POINTER(ctypes.c_uint), ctypes.POINTER(ctypes.c_uint)]
    x11.XGetImage.restype = ctypes.c_void_p
    x11.XGetImage.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_int, ctypes.c_int,
                              ctypes.c_uint, ctypes.c_uint, ctypes.c_ulong, ctypes.c_int]
    x11.XGetPixel.restype = ctypes.c_ulong
    x11.XGetPixel.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int]
    x11.XSync.argtypes = [ctypes.c_void_p, ctypes.c_int]
    x11.XCloseDisplay.argtypes = [ctypes.c_void_p]
    x11.XFree.argtypes = [ctypes.c_void_p]
    x11.XDestroyImage.argtypes = [ctypes.c_void_p]

    dpy = x11.XOpenDisplay(None)
    assert dpy, "XOpenDisplay failed"
    x11.XSync(dpy, 0)
    root = x11.XDefaultRootWindow(dpy)
    r_root, r_parent = ctypes.c_ulong(), ctypes.c_ulong()
    kids, nkids = ctypes.POINTER(ctypes.c_ulong)(), ctypes.c_uint()
    x11.XQueryTree(dpy, root, ctypes.byref(r_root), ctypes.byref(r_parent), ctypes.byref(kids), ctypes.byref(nkids))
    win = None
    gx = gy = 0
    for k in range(nkids.value):
        rr = ctypes.c_ulong()
        x, y = ctypes.c_int(), ctypes.c_int()
        w, h, bw, d = ctypes.c_uint(), ctypes.c_uint(), ctypes.c_uint(), ctypes.c_uint()
        x11.XGetGeometry(dpy, kids[k], ctypes.byref(rr), ctypes.byref(x), ctypes.byref(y),
                         ctypes.byref(w), ctypes.byref(h), ctypes.byref(bw), ctypes.byref(d))
        if (w.value, h.value) == (1024, 768):
            win, gx, gy = kids[k], x.value, y.value
    if nkids.value:
        x11.XFree(kids)
    assert win is not None, "game window not found among the root's children"
    ZPixmap, AllPlanes = 2, 0xFFFFFFFF
    im = x11.XGetImage(dpy, win, 0, 0, 1024, 768, AllPlanes, ZPixmap)
    assert im, "XGetImage failed"
    px = bytearray(1024 * 768 * 3)
    for y in range(768):
        for x in range(1024):
            v = x11.XGetPixel(im, x, y)
            i = (y * 1024 + x) * 3
            px[i], px[i + 1], px[i + 2] = (v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF
    x11.XDestroyImage(im)   # the image and its 3 MB of pixels (LeakSanitizer reports them)
    x11.XCloseDisplay(dpy)
    return (1024, 768, 3, bytes(px))


def current_frame():
    return mcrfpy.get_metrics()["current_frame"]


def after_frames(n, fn, name):
    start = current_frame()

    def tick(timer, rt):
        if current_frame() >= start + n:
            timer.stop()
            fn()
    return mcrfpy.Timer(name, tick, 1)


if CASE == "basic":
    build()
    with_entity = shot()
    ENTITY[0].visible = False
    finish(m=measure(with_entity), entity_diff=diff_count(with_entity, shot()))
elif CASE == "twice":
    build()
    a = measure(shot())
    finish(first=a, m=measure(shot()))
elif CASE == "clip":
    build(dict(clip_children=True))
    finish(m=measure(shot()))
elif CASE == "cache":
    build(dict(cache_subtree=True))
    finish(m=measure(shot()))
elif CASE == "after":
    assert not HEADLESS, "the 'after' case reads the real window"
    build()
    _keep = {}

    def first():
        _keep["shot"] = measure(shot())
        _keep["t2"] = after_frames(5, second, "second")

    def second():
        finish(shot=_keep["shot"], m=measure(x_window_capture()))
    _keep["t1"] = after_frames(3, first, "first")
else:
    raise SystemExit("unknown CASE_3D " + CASE)

if HEADLESS:
    sys.exit(0)
