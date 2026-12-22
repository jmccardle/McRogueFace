"""#732 S2: a transparent window's real pixels on X11 (private Xvfb + picom, no window manager).

  * the X window's own pixels (XGetImage of the depth-32 window) are exactly the frame's
    premultiplied bytes, _mcrf_testhooks.window_pixels(), and every one is valid premultiplied
    colour (no channel above alpha); a dev-tools overlay drawn over the scene too;
  * composited by picom (xrender) over a known backdrop window, the root reads
    p + (1 - a) * backdrop (to 1) where the window is translucent, the backdrop where it is clear,
    and p where it is opaque (spike S0 d: read the root with raw XGetImage; xwd shows the
    uncomposited pixel);
  * transparent = False again: the window's pixels are opaque (alpha 255) and the root shows the
    window, not the backdrop; until then, the window shows only frames drawn while transparent
    (buffers presented late), never a mix.
Needs the hooks build (window_pixels); SKIPs without Xvfb, xdotool, xprop, xwininfo or picom.
"""
import ctypes
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _x11_input as x
import _x11_style as st

x.need_tools("xprop", "xwininfo", "picom")

BACKDROP = (40, 80, 160)

CHILD = r'''
import _mcrf_testhooks as th

class XImage(ctypes.Structure):
    _fields_ = [("width", ctypes.c_int), ("height", ctypes.c_int), ("xoffset", ctypes.c_int),
                ("format", ctypes.c_int), ("data", ctypes.c_void_p), ("byte_order", ctypes.c_int),
                ("bitmap_unit", ctypes.c_int), ("bitmap_bit_order", ctypes.c_int),
                ("bitmap_pad", ctypes.c_int), ("depth", ctypes.c_int),
                ("bytes_per_line", ctypes.c_int), ("bits_per_pixel", ctypes.c_int)]

_x.XDefaultRootWindow.restype = ctypes.c_ulong
_x.XDefaultRootWindow.argtypes = [ctypes.c_void_p]
_x.XCloseDisplay.argtypes = [ctypes.c_void_p]
ROOT = _x.XDefaultRootWindow(_dpy)
BACKDROP = tuple(int(v) for v in os.environ["MCRF_TEST_BACKDROP"].split(","))

def grab(drawable, x0, y0, width, height):
    """(r, g, b, a) bytes of a 32 bpp ZPixmap read with XGetImage (alpha 255 for a depth-24 drawable)."""
    _x.XSync(_dpy, 0)
    p = _x.XGetImage(_dpy, int(drawable), x0, y0, width, height, 0xFFFFFFFF, 2)
    if not p:
        raise RuntimeError("XGetImage failed")
    img = XImage.from_address(p)
    assert img.bits_per_pixel == 32 and img.byte_order == 0, (img.bits_per_pixel, img.byte_order)
    raw = ctypes.string_at(img.data, img.bytes_per_line * height)
    depth = img.depth
    _x.XDestroyImage(p)
    rows = b"".join(raw[y * img.bytes_per_line: y * img.bytes_per_line + width * 4] for y in range(height))
    out = bytearray(len(rows))
    out[0::4], out[1::4], out[2::4] = rows[2::4], rows[1::4], rows[0::4]
    out[3::4] = rows[3::4] if depth == 32 else b"\xff" * (len(rows) // 4)
    return bytes(out)

def at(buf, width, px, py):
    i = (py * width + px) * 4
    return tuple(buf[i:i + 4])

def invalid(buf):
    return sum(1 for i in range(0, len(buf), 4) if max(buf[i], buf[i + 1], buf[i + 2]) > buf[i + 3])

def composite(p):
    k = 1 - p[3] / 255
    return tuple(c + b * k for c, b in zip(p[:3], BACKDROP))

def near(got, want, tol=1):
    return all(abs(g - v) <= tol for g, v in zip(got, want))

w = mcrfpy.window
caps = mcrfpy.capabilities
w.borderless = True
w.pos = (0, 0)

scene = mcrfpy.Scene("alpha")
scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(200, 200), fill_color=(200, 100, 50, 128)))
scene.children.append(mcrfpy.Frame(pos=(100, 100), size=(200, 200), fill_color=(10, 200, 250, 64)))
scene.children.append(mcrfpy.Frame(pos=(600, 100), size=(100, 100), fill_color=(20, 140, 60)))
scene.children.append(mcrfpy.Caption(text="Alpha through the frame", pos=(320, 20), fill_color=(255, 255, 0)))
scene.children.append(mcrfpy.Viewport3D(pos=(400, 300), size=(200, 200), bg_color=(30, 30, 60, 96)))
mcrfpy.current_scene = scene

state = {"step": "caps", "t": time.monotonic(), "n": 0}

def until(cond, what, limit=15.0, explain=None):
    if cond():
        return True
    if time.monotonic() - state["t"] > limit:
        check(False, "timed out waiting for " + what + (": " + explain() if explain else ""))
        _x.XCloseDisplay(_dpy)
        finish()
    return False

def go(step):
    state["step"] = step
    state["t"] = time.monotonic()
    state["n"] = 0

POINTS = ((50, 50, "half-alpha Frame"), (150, 150, "two Frames overlapping"),
          (250, 250, "quarter-alpha Frame"), (650, 150, "opaque Frame"),
          (500, 400, "Viewport3D background"), (900, 700, "nothing"))

def tick(timer, runtime):
    s = state["step"]
    state["n"] += 1
    if s == "caps":
        if not until(lambda: caps.window_transparent, "window_transparent with picom"):
            return
        w.transparent = True
        go("drawn")
    elif s == "drawn":
        # Timer ticks are not frames (a slow tick is caught up): wait on what the window shows.
        def transparent_shown():
            if info(WIN).get("Map State") != "IsViewable":
                return False
            return pixel(WIN, 900, 700) == (0, 0, 0, 0)
        if not until(transparent_shown, "the window to show a transparent frame"):
            return
        i = info(WIN)
        check(i.get("Depth") == "32", "depth-32 window")
        width, height = int(i["Width"]), int(i["Height"])
        fw, fh, frame = th.window_pixels()
        check((fw, fh) == (width, height), "window_pixels is the window's size (%r)" % ((fw, fh),))
        win = grab(WIN, 0, 0, width, height)
        same = win == frame
        if not same:
            diff = [i // 4 for i in range(0, len(win), 4) if win[i:i + 4] != frame[i:i + 4]]
            print("  first difference at %r: window %r, frame %r (%d pixels)" % (
                (diff[0] % width, diff[0] // width), at(win, width, diff[0] % width, diff[0] // width),
                at(frame, width, diff[0] % width, diff[0] // width), len(diff)))
        check(same, "the X window's pixels are the frame's premultiplied bytes, every one")
        check(invalid(win) == 0, "every window pixel is premultiplied colour")
        check(at(win, width, 900, 700) == (0, 0, 0, 0), "a clear pixel is (0, 0, 0, 0)")
        check(at(win, width, 50, 50) == (100, 50, 25, 128), "half-alpha Frame: %r" % (at(win, width, 50, 50),))
        state["win"], state["width"] = win, width
        go("composited")
    elif s == "composited":
        win, width = state["win"], state["width"]
        ax, ay = int(info(WIN)["Absolute upper-left X"]), int(info(WIN)["Absolute upper-left Y"])
        def root_ok():
            return all(near(at(grab(ROOT, ax + px, ay + py, 1, 1), 1, 0, 0)[:3],
                            composite(at(win, width, px, py))) for px, py, _ in POINTS)
        if not until(root_ok, "picom to composite the window over the backdrop"):
            for px, py, what in POINTS:
                print("  %s: root %r, want %r" % (what, at(grab(ROOT, ax + px, ay + py, 1, 1), 1, 0, 0),
                                                composite(at(win, width, px, py))))
            return
        for px, py, what in POINTS:
            got = at(grab(ROOT, ax + px, ay + py, 1, 1), 1, 0, 0)[:3]
            check(near(got, composite(at(win, width, px, py))),
                  "%s composited: root %r = p + (1 - a) * backdrop" % (what, got))
        check(near(at(grab(ROOT, ax + 900, ay + 700, 1, 1), 1, 0, 0)[:3], BACKDROP, 0),
              "a clear pixel shows the backdrop exactly")
        # The developer tools: the overlay pass over a transparent frame, in the window and the hook.
        mcrfpy.set_dev_console(True)
        from mcrfpy import automation
        automation.keyDown("`")
        automation.keyUp("`")
        go("overlay")
    elif s == "overlay":
        i = info(WIN)
        width, height = int(i["Width"]), int(i["Height"])
        def console_shown():
            state["now"] = grab(WIN, 0, 0, width, height)
            state["frame"] = th.window_pixels()[2]
            return state["now"] != state["win"] and state["now"] == state["frame"]
        def explain():
            win, frame = state["now"], state["frame"]
            if win == state["win"]:
                return "the window still shows the scene alone"
            diff = [i // 4 for i in range(0, len(win), 4) if win[i:i + 4] != frame[i:i + 4]]
            p = (diff[0] % width, diff[0] // width)
            return "first difference at %r: window %r, frame %r (%d pixels)" % (
                p, at(win, width, *p), at(frame, width, *p), len(diff))
        if not until(console_shown, "the developer console drawn, the window equal to window_pixels()",
                     explain=explain):
            return
        win = state["now"]
        check(True, "with the developer console: window pixels = window_pixels() bytes")
        check(invalid(win) == 0, "with the developer console: every pixel premultiplied")
        from mcrfpy import automation
        automation.keyDown("`")
        automation.keyUp("`")
        w.transparent = False
        # The transparent frames already drawn: until the window shows an opaque one, it may
        # still present these (buffers drawn before the switch), and nothing else.
        state["seen"] = {state["win"], state["now"]}
        state["lag"] = 0
        go("opaque")
    elif s == "opaque":
        # Timer ticks are not frames (a slow tick is caught up), so wait on what the window shows.
        i = info(WIN)
        width, height = int(i["Width"]), int(i["Height"])
        ax, ay = int(i["Absolute upper-left X"]), int(i["Absolute upper-left Y"])
        if "opaque_win" not in state:
            win = grab(WIN, 0, 0, width, height)
            if all(a == 255 for a in win[3::4]):
                state["opaque_win"] = win
                check(True, "opaque again: every window pixel has alpha 255 (after %d samples of "
                            "earlier transparent frames)" % state["lag"])
            elif win in state["seen"]:
                state["lag"] += 1          # a buffer drawn before the switch, still presented
                until(lambda: False, "every window pixel to have alpha 255 once opaque again")
                return
            else:
                check(False, "opaque again: the window showed a frame that is neither opaque nor one "
                             "drawn while transparent (%d pixels below 255)" % sum(a != 255 for a in win[3::4]))
                _x.XCloseDisplay(_dpy)
                finish()
        win = state["opaque_win"]
        def root_shows_window():
            return all(at(grab(ROOT, ax + px, ay + py, 1, 1), 1, 0, 0)[:3] == at(win, width, px, py)[:3]
                       for px, py, _ in POINTS)
        if not until(root_shows_window, "the opaque window to cover the backdrop"):
            return
        check(True, "opaque again: the root shows the window, not the backdrop")
        _x.XCloseDisplay(_dpy)
        finish()

mcrfpy.Timer("tick", tick, 30)
'''


def backdrop(display):
    """A full-screen window of BACKDROP colour under the engine's (picom paints the bare root
    black). Returns (lib, connection); the window lives as long as the connection."""
    lib = ctypes.CDLL("libX11.so.6")
    lib.XOpenDisplay.restype = ctypes.c_void_p
    lib.XOpenDisplay.argtypes = [ctypes.c_char_p]
    lib.XDefaultRootWindow.restype = ctypes.c_ulong
    lib.XDefaultRootWindow.argtypes = [ctypes.c_void_p]
    lib.XCreateSimpleWindow.restype = ctypes.c_ulong
    lib.XCreateSimpleWindow.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_int, ctypes.c_int,
                                        ctypes.c_uint, ctypes.c_uint, ctypes.c_uint, ctypes.c_ulong,
                                        ctypes.c_ulong]
    lib.XMapWindow.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
    lib.XSync.argtypes = [ctypes.c_void_p, ctypes.c_int]
    lib.XCloseDisplay.argtypes = [ctypes.c_void_p]
    d = lib.XOpenDisplay(display.encode())
    if not d:
        raise RuntimeError("could not open " + display)
    r, g, b = BACKDROP
    win = lib.XCreateSimpleWindow(d, lib.XDefaultRootWindow(d), 0, 0, x.SCREEN[0], x.SCREEN[1], 0, 0,
                                  (r << 16) | (g << 8) | b)
    lib.XMapWindow(d, win)
    lib.XSync(d, 0)
    return lib, d


check = x.Checks()
with x.Display() as d:
    st.intern_atoms(d.name, ["_MOTIF_WM_HINTS"])
    lib, conn = backdrop(d.name)
    picom = subprocess.Popen(["picom", "--config", "/dev/null", "--backend", "xrender",
                              "--no-vsync", "--no-frame-pacing", "--no-fading-openclose"],
                             env=d.env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        st.collect(check, "alpha", *st.run_child(d.env, CHILD, timeout=120,
                                                extra_env={"MCRF_TEST_BACKDROP": "%d,%d,%d" % BACKDROP}))
    finally:
        picom.terminate()
        try:
            picom.wait(10)
        except subprocess.TimeoutExpired:
            picom.kill()
            picom.wait()
        lib.XCloseDisplay(conn)
check.finish()
