"""#788: Window.center() centres on the usable area of the display the window is on.

It used to centre on `platform::desktopSize()` (the primary display's whole size). It now
centres on `platform::Window::workArea()`, the source of `Window.work_area`: SDL's
`SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(window))`.

A private Xvfb (never the inherited DISPLAY) with no window manager:
  * with no _NET_WORKAREA on the root window, the usable area is the whole screen, so the
    result is today's: the window centred on the screen;
  * with a _NET_WORKAREA (what a desktop's panels publish; SDL's X11 driver reads it), the
    window is centred in that area, which the old code ignored;
  * the X window is mapped where `pos` says.

Two monitors cannot be had on Xvfb as SDL sees them: SDL's X11 driver makes one display per
RandR output, Xvfb has one output per X screen, `-screen 0 ... -screen 1 ...` gives two X
screens (a window lives on one), `+xinerama` stacks every head at (0, 0), and
`xrandr --setmonitor` adds RandR monitors, which SDL does not read. So the per-display half is
covered by `work_area` being the window's display's (SDL_GetDisplayForWindow), and the
centring by the work-area case below. SKIPs without Xvfb, xdotool, xprop or xwininfo.
"""
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _x11_input as x
import _x11_style as st

x.need_tools("xprop", "xwininfo")   # need_tools always requires Xvfb and xdotool too

SW, SH = x.SCREEN

BODY = r'''
w = mcrfpy.window
w.resolution = (640, 480)
want_area = WANT_AREA
check(w.work_area == want_area, "work_area is %r (%r)" % (want_area, w.work_area))
ax, ay, aw, ah = want_area
want = (ax + (aw - 640) // 2, ay + (ah - 480) // 2)
w.center()
check((w.pos.x, w.pos.y) == want, "center() puts the window at %r (%r)" % (want, (w.pos.x, w.pos.y)))
mcrfpy.current_scene = mcrfpy.Scene("c")
n = [0]
def tick(timer, runtime):
    n[0] += 1
    if n[0] == 3:
        i = info(WIN)
        got = (int(i.get("Absolute upper-left X")), int(i.get("Absolute upper-left Y")))
        check(got == want, "the X window is mapped at %r (%r)" % (want, got))
        w.pos = (0, 0)
        w.center()
        check((w.pos.x, w.pos.y) == want, "center() on a mapped window: %r (%r)" % (want, (w.pos.x, w.pos.y)))
        finish()
mcrfpy.Timer("tick", tick, 30)
'''


def root_workarea(display, value):
    """Publish _NET_WORKAREA (x, y, w, h) on the root window, as a desktop's panels do."""
    subprocess.run(["xprop", "-root", "-f", "_NET_WORKAREA", "32c", "-set", "_NET_WORKAREA",
                    ",".join(str(v) for v in value)],
                   env=dict(os.environ, DISPLAY=display), check=True, timeout=30)


check = x.Checks()
with x.Display() as d:
    # No panels (a fresh Xvfb has no _NET_WORKAREA): the usable area is the screen, and the
    # result is what center() always did.
    st.collect(check, "whole screen",
               *st.run_child(d.env, BODY.replace("WANT_AREA", repr((0, 0, SW, SH)))))
    # Panels: 160 px on the left, 100 px at the top, 20 px at the bottom. Centred in the rest.
    area = (160, 100, SW - 160, SH - 120)
    root_workarea(d.name, area)
    st.collect(check, "work area",
               *st.run_child(d.env, BODY.replace("WANT_AREA", repr(area))))
check.finish()
