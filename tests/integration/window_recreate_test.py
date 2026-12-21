"""#757 (#731 B3): setting mcrfpy.window.resolution or .fullscreen keeps the window's style,
vsync and framerate limit, and fullscreen is the window's stored state, not a size comparison.

Before: either setter re-created the window with the Fixed style (a resizable window lost its
resize border), reset the frame limit to 60 whatever framerate_limit said, and fullscreen was
read as "the window is the desktop's size", so a windowed window of that size read True.

Checked in a windowed child on a private Xvfb (no window manager, 1280x800):
  * resizable is read from the X window's WM_NORMAL_HINTS (xprop): a window the user cannot
    resize has a maximum size equal to its minimum;
  * framerate_limit and vsync read back from the platform window (#757 adds them to it), after
    every change. vsync reads what the window does, not what was asked (#731, the fallback
    rule: an absent capability degrades, warns once and can be queried): a display that refuses
    a swap interval of 1 (Xvfb's GL does, once the SDL3 backend's context exists) reads False,
    and the backend says so once on stderr ("...vsync..."); the SFML backend cannot tell and
    reads what was asked. Either way the value is kept by every later change;
  * resolution == the desktop's size while windowed: fullscreen stays False;
  * fullscreen True, then False: back to the style and size it had. On this display, which has
    no window manager, the SDL3 backend cannot go fullscreen (SDL asks the window manager) and
    raises RuntimeError saying so, leaving the window as it was; that outcome is checked instead.

All of it before the child's first frame, so no drawing is needed (_x11_input.py). SKIPs
without xdotool, xprop or Xvfb.
"""
import _x11_input as x

x.need_tools("xprop")

CHILD = r'''
import re
W = mcrfpy.window
def resizable():
    hints = subprocess.run(["xprop", "-id", find_window(), "WM_NORMAL_HINTS"],
                           capture_output=True, text=True).stdout
    lo = re.search(r"minimum size: (\d+) by (\d+)", hints)
    hi = re.search(r"maximum size: (\d+) by (\d+)", hints)
    return not (lo and hi and lo.groups() == hi.groups())
def state(tag):
    print("STATE %s res=%dx%d full=%d resizable=%d fps=%d vsync=%d title=%s" % (
        tag, W.resolution[0], W.resolution[1], W.fullscreen, resizable(), W.framerate_limit,
        W.vsync, W.title == TITLE), flush=True)
mcrfpy.current_scene = mcrfpy.Scene("recreate")
state("start")
W.framerate_limit = 30
W.vsync = True
state("settings")
W.resolution = (800, 600)
state("resolution")
W.resolution = DESKTOP
state("desktop-sized")
W.resolution = (800, 600)
try:
    W.fullscreen = True
    state("fullscreen")
except RuntimeError as e:
    # SDL3 makes an X11 window fullscreen through the window manager, and this display has none.
    print("NOFULLSCREEN " + str(e), flush=True)
    state("fullscreen-refused")
W.fullscreen = False
state("windowed")
W.fullscreen = False
state("windowed-again")
done()
'''.replace("DESKTOP", repr(x.SCREEN), 1)

with x.Display() as d:
    rc, lines, err = d.run_child(CHILD)

check = x.Checks()
x.report_child(check, rc, lines, err)
states = {}
for l in lines:
    if l.startswith("STATE "):
        tag, *fields = l.split()[1:]
        states[tag] = dict(f.split("=", 1) for f in fields)

W, H = x.SCREEN
expected = {
    "start":          dict(res="1024x768", full="0", resizable="1", fps="60", vsync="0", title="True"),
    "settings":       dict(res="1024x768", full="0", resizable="1", fps="30", vsync="1", title="True"),
    "resolution":     dict(res="800x600", full="0", resizable="1", fps="30", vsync="1", title="True"),
    "desktop-sized":  dict(res="%dx%d" % (W, H), full="0", resizable="1", fps="30", vsync="1", title="True"),
    # One or the other (see below).
    "fullscreen":     dict(res="%dx%d" % (W, H), full="1", fps="30", vsync="1", title="True"),
    "fullscreen-refused": dict(res="800x600", full="0", resizable="1", fps="30", vsync="1", title="True"),
    "windowed":       dict(res="800x600", full="0", resizable="1", fps="30", vsync="1", title="True"),
    "windowed-again": dict(res="800x600", full="0", resizable="1", fps="30", vsync="1", title="True"),
}
# vsync: granted (1) or refused (0, warned once); whichever, every later state keeps it.
granted = states.get("settings", {}).get("vsync")
warnings = [l for l in err.splitlines() if "vsync" in l.lower() and "Warning" in l]
if granted == "0":
    check(len(warnings) == 1, "a refused vsync is warned about once on stderr (got %r)" % (warnings,))
else:
    check(granted == "1" and not warnings,
          "vsync granted reads True with no warning (vsync=%r, warnings %r)" % (granted, warnings))
for tag, want in expected.items():
    if tag not in ("start",):
        want["vsync"] = granted

refused = [l for l in lines if l.startswith("NOFULLSCREEN ")]
if refused:
    # Without a window manager the SDL3 backend cannot make the window fullscreen (SDL asks the
    # window manager), and says so; the window is left as it was. The SFML backend can.
    check("window manager" in refused[0], "a refused fullscreen says why: %r" % refused[0])
    del expected["fullscreen"]
else:
    del expected["fullscreen-refused"]
for tag, want in expected.items():
    have = states.get(tag)
    if not check(have is not None, "%s: reported" % tag):
        continue
    for k, v in want.items():
        check(have.get(k) == v, "%s: %s == %s (got %s)" % (tag, k, v, have.get(k)))
check.finish()
