"""#732 S1: window styles on a real X server (private Xvfb, no window manager).

Checked with xprop/xwininfo and Xlib, from the windowed child's own startup script and timers:
  * the window is created hidden (Q3): unmapped through the startup script, mapped by its first
    present; hide() keeps it unmapped through its first frames, show() maps it;
  * every window is on the 32-bit ARGB visual (Q1), and an opaque one carries
    _NET_WM_OPAQUE_REGION for its whole area, kept right on resize; its pixels have alpha 255;
  * borderless sets _MOTIF_WM_HINTS (decorations 0), focusable=False sets WM_HINTS.input False;
  * with no window manager and no compositor, always_on_top, skip_taskbar and transparent raise
    RuntimeError with exactly capabilities.why()'s text (Q4), and the style is left unchanged;
  * pos round-trips (before and after mapping), work_area is the screen, mouse.desktop_pos is
    the X pointer;
  * MCRF_X11_VISUAL=default keeps the 24-bit visual and reports transparency absent; any other
    value fails the run naming the two choices.
The no-WM probes of _NET_WM_STATE_ABOVE / _SKIP_TASKBAR / _WINDOW_TYPE_UTILITY need a window
manager to be honoured at all: window_style_wm_test.py has them. SKIPs without Xvfb, xdotool,
xprop or xwininfo.
"""
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _x11_input as x
import _x11_style as st

x.need_tools("xprop", "xwininfo")

MAIN = r'''
w = mcrfpy.window
caps = mcrfpy.capabilities
i = info(WIN)
check(i.get("Map State") == "IsUnMapped", "unmapped during the startup script (%r)" % i.get("Map State"))
check(i.get("Depth") == "32", "the window is on the 32-bit ARGB visual (depth %r)" % i.get("Depth"))
check(prop(WIN, "_NET_WM_OPAQUE_REGION") == "0, 0, 1024, 768",
      "_NET_WM_OPAQUE_REGION covers the opaque window (%r)" % prop(WIN, "_NET_WM_OPAQUE_REGION"))
check(prop(WIN, "_NET_WM_BYPASS_COMPOSITOR") == "1", "_NET_WM_BYPASS_COMPOSITOR is SDL's 1")
check(w.visible is True, "visible is True before the first frame (shown at it)")
check(caps.video_driver == "x11", "video_driver is x11 (%r)" % caps.video_driver)
check(caps.renderer and caps.renderer.startswith("OpenGL"), "renderer named (%r)" % caps.renderer)
for name in ("window_borderless", "window_unfocusable", "window_position"):
    check(getattr(caps, name) is True, "%s is True on X11" % name)

w.borderless = True
check(w.borderless is True, "borderless reads back True")
check(prop(WIN, "_MOTIF_WM_HINTS").replace(" ", "") == "0x2,0x0,0x0,0x0,0x0",
      "borderless: _MOTIF_WM_HINTS decorations 0 (%r)" % prop(WIN, "_MOTIF_WM_HINTS"))
w.borderless = False
check(prop(WIN, "_MOTIF_WM_HINTS").replace(" ", "") == "0x2,0x0,0x1,0x0,0x0",
      "borderless False: decorations 1 (%r)" % prop(WIN, "_MOTIF_WM_HINTS"))

w.focusable = False
check(w.focusable is False, "focusable reads back False")
check("input focus: False" in sh("xprop", "-id", WIN, "WM_HINTS"), "WM_HINTS.input is False")
w.focusable = True
check("input focus: True" in sh("xprop", "-id", WIN, "WM_HINTS"), "WM_HINTS.input is True again")

for name, cap in (("always_on_top", "window_always_on_top"), ("skip_taskbar", "window_skip_taskbar"),
                  ("transparent", "window_transparent")):
    check(getattr(caps, cap) is False, "%s is False with no WM/compositor" % cap)
    try:
        setattr(w, name, True)
        check(False, "%s = True raised" % name)
    except RuntimeError as e:
        check(str(e) == caps.why(cap), "%s = True raises why(): %r" % (name, str(e)))
    check(getattr(w, name) is False, "%s unchanged after the refusal" % name)
    setattr(w, name, False)   # what is already there: no request, no raise
check("_NET_WM_STATE_ABOVE" not in prop(WIN, "_NET_WM_STATE"), "no _NET_WM_STATE_ABOVE was set")

w.pos = (100, 50)
check((w.pos.x, w.pos.y) == (100, 50), "pos reads back (100, 50) before mapping (%r)" % (w.pos,))
check(w.work_area == (0, 0, 1280, 800), "work_area is the screen (%r)" % (w.work_area,))
sh("xdotool", "mousemove", "300", "200")
dp = mcrfpy.mouse.desktop_pos
check((dp.x, dp.y) == (300, 200), "mouse.desktop_pos is the X pointer (%r)" % (dp,))

scene = mcrfpy.Scene("style")
scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=(0, 0, 255)))
scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(200, 200), fill_color=(255, 0, 0, 128)))
mcrfpy.current_scene = scene
n = [0]
def tick(timer, runtime):
    n[0] += 1
    if n[0] == 2:   # the first frame has been presented
        i = info(WIN)
        check(i.get("Map State") == "IsViewable", "mapped by the first present (%r)" % i.get("Map State"))
        check((i.get("Absolute upper-left X"), i.get("Absolute upper-left Y")) == ("100", "50"),
              "mapped where pos said (%r, %r)" % (i.get("Absolute upper-left X"), i.get("Absolute upper-left Y")))
        check((w.pos.x, w.pos.y) == (100, 50), "pos reads (100, 50) mapped (%r)" % (w.pos,))
        a, r, g, b = pixel(WIN, 100, 100)
        check(a == 255 and (r, g, b) == (128, 0, 127), "a translucent Frame over an opaque one: alpha 255 (%r)" % ((a, r, g, b),))
        a, r, g, b = pixel(WIN, 600, 600)
        check(a == 255 and (r, g, b) == (0, 0, 255), "opaque content: alpha 255 (%r)" % ((a, r, g, b),))
        w.pos = (40, 30)
        check((w.pos.x, w.pos.y) == (40, 30), "pos moves a mapped window (%r)" % (w.pos,))
        w.resolution = (800, 600)
        check(prop(WIN, "_NET_WM_OPAQUE_REGION") == "0, 0, 800, 600",
              "the opaque region follows a resize (%r)" % prop(WIN, "_NET_WM_OPAQUE_REGION"))
    if n[0] == 4:
        i = info(WIN)
        check((i.get("Absolute upper-left X"), i.get("Absolute upper-left Y")) == ("40", "30"),
              "the X window moved (%r, %r)" % (i.get("Absolute upper-left X"), i.get("Absolute upper-left Y")))
        finish()
mcrfpy.Timer("tick", tick, 30)
'''

HIDDEN = r'''
w = mcrfpy.window
w.hide()
check(w.visible is False, "hide() before the first frame: visible False")
n = [0]
def tick(timer, runtime):
    n[0] += 1
    if n[0] == 4:
        check(info(WIN).get("Map State") == "IsUnMapped", "a hidden window stays unmapped through its first frames")
        check(w.visible is False, "visible still False")
        w.show()
        check(info(WIN).get("Map State") == "IsViewable", "show() maps it at once")
        check(w.visible is True, "visible True")
        w.visible = False
        check(info(WIN).get("Map State") == "IsUnMapped", "visible = False unmaps it")
        w.visible = True
        check(info(WIN).get("Map State") == "IsViewable", "visible = True maps it")
        finish()
mcrfpy.Timer("tick", tick, 30)
'''

DEFAULT_VISUAL = r'''
caps = mcrfpy.capabilities
check(info(WIN).get("Depth") == "24", "MCRF_X11_VISUAL=default: 24-bit visual (%r)" % info(WIN).get("Depth"))
check(caps.window_transparent is False and "MCRF_X11_VISUAL=default" in caps.why("window_transparent"),
      "transparency reported absent, naming the switch: %r" % caps.why("window_transparent"))
check(prop(WIN, "_NET_WM_OPAQUE_REGION") == "0, 0, 1024, 768", "still marked opaque")
finish()
'''

# The window's REAL pixels (XGetImage, not a screenshot: offscreen targets are never the window)
# over a plain scene and over a Viewport3D on a coloured backdrop: colour as drawn, alpha 255.
# A Viewport3D's FBO composite used to be added onto what was behind it while the window's alpha
# writes were masked (Frame (100,0,0) + viewport bg (30,30,60) showed (130,30,60)).
PIXELS = r'''
scene = mcrfpy.Scene("pixels")
scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=(100, 0, 0)))
scene.children.append(mcrfpy.Frame(pos=(600, 100), size=(200, 200), fill_color=(20, 140, 60)))
vp = mcrfpy.Viewport3D(pos=(100, 100), size=(300, 300), bg_color=(30, 30, 60))
scene.children.append(vp)
mcrfpy.current_scene = scene
state = {"n": 0}
def tick(timer, runtime):
    state["n"] += 1
    if state["n"] < 3:
        return
    timer.stop()
    check(info(WIN).get("Map State") == "IsViewable", "the window is mapped")
    for (px, py, want, what) in ((50, 50, (255, 100, 0, 0), "the scene's backdrop"),
                                 (700, 200, (255, 20, 140, 60), "a frame on it"),
                                 (250, 250, (255, 30, 30, 60), "a Viewport3D's background over the backdrop")):
        got = pixel(WIN, px, py)
        check(got == want, "%s: window pixel (a,r,g,b) %r == %r" % (what, got, want))
    finish()
mcrfpy.Timer("pixels", tick, 30)
'''

# Fullscreen asked for before the first frame (the window has never been mapped): SDL would keep
# the request pending and report it done. It is carried out at the first map; with no window
# manager nothing makes an X11 window fullscreen, so it is shown windowed, with one warning.
FULLSCREEN = r'''
w = mcrfpy.window
w.fullscreen = True
check(w.fullscreen is True, "before the first frame fullscreen reads the request")
mcrfpy.current_scene = mcrfpy.Scene("fs")
state = {"n": 0}
def tick(timer, runtime):
    state["n"] += 1
    if state["n"] < 3:
        return
    timer.stop()
    check(w.fullscreen is False, "after the first frame (no WM) fullscreen reads False")
    check(info(WIN).get("Width") == "1024", "the window is its windowed size (%r)" % info(WIN).get("Width"))
    finish()
mcrfpy.Timer("fs", tick, 30)
'''

check = x.Checks()
with x.Display() as d:
    st.intern_atoms(d.name, ["_MOTIF_WM_HINTS"])
    st.collect(check, "main", *st.run_child(d.env, MAIN))
    st.collect(check, "hidden", *st.run_child(d.env, HIDDEN))
    st.collect(check, "pixels", *st.run_child(d.env, PIXELS))
    rc, lines, err = st.run_child(d.env, FULLSCREEN)
    st.collect(check, "fullscreen", rc, lines, err)
    check(err.count("no fullscreen window: the window system did not make the window fullscreen") == 1,
          "fullscreen: one warning says the window is shown windowed (%r)" % err[-400:])
    st.collect(check, "default visual", *st.run_child(d.env, DEFAULT_VISUAL,
                                                       extra_env={"MCRF_X11_VISUAL": "default"}))
    # --capabilities has no game window, only the GL context's hidden carrier: its visual is the
    # one checked (32-bit here), so transparency is refused for the compositor, not the visual.
    r = subprocess.run([sys.executable, "--capabilities"], env=dict(d.env), capture_output=True,
                       text=True, timeout=60)
    line = [l for l in r.stdout.splitlines() if l.strip().startswith("window_transparent")]
    check(r.returncode == 0 and line and "no compositing manager" in line[0],
          "--capabilities (only the GL carrier): transparency refused for the compositor (%r)" % (line,))
    rc, lines, err = st.run_child(d.env, "finish()\n", extra_env={"MCRF_X11_VISUAL": "bogus"})
    check(rc == 1 and "mcrogueface: MCRF_X11_VISUAL='bogus'" in err and "'default'" in err,
          "MCRF_X11_VISUAL=bogus fails the run, naming the choices (rc=%r, %r)" % (rc, err[-300:]))
check.finish()
