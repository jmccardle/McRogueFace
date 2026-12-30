"""#732 S1: window styles under a window manager and a compositor (private Xvfb + marco + picom).

  * marco advertises _NET_WM_STATE_ABOVE and _SKIP_TASKBAR: the capabilities are True, and
    always_on_top / skip_taskbar set the atoms (and _NET_WM_WINDOW_TYPE_UTILITY);
  * skip_taskbar re-creates the native window in place, before the first frame (still unmapped,
    same visual, opaque region, other styles kept) and after it (mapped again): the render
    device follows it, so the frames after are drawn into the new window (its pixels);
  * an always-on-top window stays above a window raised over it (_NET_CLIENT_LIST_STACKING),
    and drops below it once always_on_top is False;
  * the capabilities are live: transparency flips True when picom starts and False when it
    stops, on-top and skip-taskbar flip False when marco stops; a request without them raises
    capabilities.why()'s text. transparent=True removes _NET_WM_OPAQUE_REGION and asks the
    compositor never to bypass the window (_NET_WM_BYPASS_COMPOSITOR 2); False puts both back.
An external input of the suite: SKIPs without Xvfb, xdotool, xprop, xwininfo, marco, picom or
xlogo.
"""
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _x11_input as x
import _x11_style as st

x.need_tools("xprop", "xwininfo", "marco", "picom", "xlogo")

CHILD = r'''
import signal
import threading
w = mcrfpy.window
caps = mcrfpy.capabilities
MARCO = int(os.environ["MCRF_TEST_MARCO_PID"])

def stacking():
    root = sh("xprop", "-root", "_NET_CLIENT_LIST_STACKING")
    return [int(t, 16) for t in root.split("#", 1)[1].replace(",", " ").split()] if "#" in root else []

def mapped(win):
    return info(win).get("Map State") == "IsViewable"

check(caps.window_always_on_top is True, "marco: window_always_on_top is True (%r)" % caps.why("window_always_on_top"))
check(caps.window_skip_taskbar is True, "marco: window_skip_taskbar is True")
check(caps.window_transparent is False, "no compositor yet: window_transparent is False")

w.always_on_top = True
check(w.always_on_top is True, "always_on_top reads back True")
check("_NET_WM_STATE_ABOVE" in prop(WIN, "_NET_WM_STATE"), "_NET_WM_STATE_ABOVE set (%r)" % prop(WIN, "_NET_WM_STATE"))
w.borderless = True

old = WIN
w.skip_taskbar = True
WIN = find_window()
check(WIN != old, "skip_taskbar re-created the native window (%s -> %s)" % (old, WIN))
check(info(old).get("Map State") is None, "the old X window is gone")
check(w.skip_taskbar is True, "skip_taskbar reads back True")
check("_NET_WM_WINDOW_TYPE_UTILITY" in prop(WIN, "_NET_WM_WINDOW_TYPE"), "utility window type")
check("_NET_WM_STATE_SKIP_TASKBAR" in prop(WIN, "_NET_WM_STATE"), "_NET_WM_STATE_SKIP_TASKBAR set")
check(w.always_on_top is True and w.borderless is True, "the re-created window kept its other styles")
check(info(WIN).get("Map State") == "IsUnMapped", "re-created before the first frame: still unmapped")
check(info(WIN).get("Depth") == "32", "re-created on the ARGB visual")
check(prop(WIN, "_NET_WM_OPAQUE_REGION") == "0, 0, 1024, 768", "re-created window marked opaque")
w.borderless = False

scene = mcrfpy.Scene("wm")
scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=(0, 0, 255)))
mcrfpy.current_scene = scene

state = {"step": "first", "t": time.monotonic(), "logo": None, "picom": None}

# limit: ends a hang, never a slow run (tests/README.md)
def until(cond, what, limit=300):
    """True once cond() holds; fails the check after `limit` seconds."""
    if cond():
        return True
    if time.monotonic() - state["t"] > limit:
        check(False, "timed out waiting for " + what)
        finish()
    return False

def go(step):
    state["step"] = step
    state["t"] = time.monotonic()

def tick(timer, runtime):
    global WIN
    s = state["step"]
    if s == "first":
        if not until(lambda: mapped(WIN), "the first present to map the window"):
            return
        check(pixel(WIN, 500, 400) == (255, 0, 0, 255), "the device draws into the re-created window (%r)" % (pixel(WIN, 500, 400),))
        # DEVNULL: xlogo must not hold the child's stdout open (the harness reads it to EOF)
        state["logo"] = subprocess.Popen(["xlogo", "-geometry", "300x300+200+200"], stdout=subprocess.DEVNULL,
                                         stderr=subprocess.DEVNULL)
        go("logo")
    elif s == "logo":
        ids = sh("xdotool", "search", "--onlyvisible", "--class", "xlogo").split()
        if not until(lambda: bool(ids), "xlogo to map"):
            return
        state["logo_id"] = int(ids[0])
        sh("xdotool", "windowactivate", "--sync", ids[0])
        go("above")
    elif s == "above":
        st_ = stacking()
        me, logo = int(WIN), state["logo_id"]
        if not until(lambda: me in st_ and logo in st_, "both windows in _NET_CLIENT_LIST_STACKING"):
            return
        check(st_.index(me) > st_.index(logo), "always_on_top: above xlogo raised over it (%r)" % st_)
        w.always_on_top = False
        check("_NET_WM_STATE_ABOVE" not in prop(WIN, "_NET_WM_STATE"), "always_on_top False clears the state")
        sh("xdotool", "windowactivate", "--sync", str(logo))
        go("below")
    elif s == "below":
        st_ = stacking()
        if not until(lambda: st_.index(int(WIN)) < st_.index(state["logo_id"]), "xlogo to rise above"):
            return
        check(True, "not on top: xlogo raised above it (%r)" % st_)
        old = WIN
        w.skip_taskbar = False
        WIN = find_window()
        check(WIN != old, "skip_taskbar False re-created the mapped window")
        check("_NET_WM_WINDOW_TYPE_NORMAL" in prop(WIN, "_NET_WM_WINDOW_TYPE"), "a normal window again")
        go("remapped")
    elif s == "remapped":
        if not until(lambda: mapped(WIN) and pixel(WIN, 500, 400) == (255, 0, 0, 255),
                     "the re-created mapped window to be shown and drawn"):
            return
        check(True, "re-created while mapped: shown again and drawn into")
        # #732 S1: a re-create from a thread holding mcrfpy.lock() runs on the device thread
        # (the main thread, in the lock's window); without the lock it is refused.
        res = state["thread"] = {}
        def worker():
            try:
                w.skip_taskbar = True
                res["unlocked"] = "no raise"
            except RuntimeError as e:
                res["unlocked"] = str(e)
            try:
                caps.window_always_on_top
                res["caps_unlocked"] = "no raise"
            except RuntimeError as e:
                res["caps_unlocked"] = str(e)
            with mcrfpy.lock():
                w.skip_taskbar = True
                res["applied"] = w.skip_taskbar
                res["caps"] = (caps.window_always_on_top, caps.why("window_transparent") != "", caps.report().count("\n"))
        state["worker"] = threading.Thread(target=worker)
        state["worker"].start()
        go("thread")
    elif s == "thread":
        if not until(lambda: not state["worker"].is_alive(), "the worker thread"):
            return
        res = state["thread"]
        check("mcrfpy.lock()" in res.get("unlocked", ""), "skip_taskbar from a thread without the lock raises (%r)" % res.get("unlocked"))
        check("mcrfpy.lock()" in res.get("caps_unlocked", ""), "capabilities from a thread without the lock raise (%r)" % res.get("caps_unlocked"))
        check(res.get("applied") is True, "skip_taskbar from a mcrfpy.lock() holder re-created the window (%r)" % res.get("applied"))
        check(res.get("caps", (None,))[0] is True and res["caps"][1] is True and res["caps"][2] > 10,
              "capabilities answered for the lock holder (%r)" % (res.get("caps"),))
        old = WIN
        WIN = find_window()
        check(WIN != old and "_NET_WM_STATE_SKIP_TASKBAR" in prop(WIN, "_NET_WM_STATE"),
              "the re-created window is a skip-taskbar window (%s -> %s)" % (old, WIN))
        w.skip_taskbar = False
        WIN = find_window()
        go("thread-remapped")
    elif s == "thread-remapped":
        if not until(lambda: mapped(WIN) and pixel(WIN, 500, 400) == (255, 0, 0, 255),
                     "the window re-created from the thread to be shown and drawn"):
            return
        check(True, "frames continue after a re-create from another thread")
        sh("xdotool", "windowminimize", "--sync", str(int(WIN)))
        go("minimized")
    elif s == "minimized":
        if not until(lambda: "_NET_WM_STATE_HIDDEN" in prop(WIN, "_NET_WM_STATE"), "marco to minimize the window"):
            return
        # at once, in the frame that saw it: the re-create reads the window system's latest state
        old = WIN
        w.skip_taskbar = True
        WIN = find_window()
        go("still-minimized")
        state["old"] = old
    elif s == "still-minimized":
        if not until(lambda: "_NET_WM_STATE_HIDDEN" in prop(WIN, "_NET_WM_STATE"), "the re-created window to be minimized"):
            return
        check(WIN != state["old"] and "_NET_WM_STATE_SKIP_TASKBAR" in prop(WIN, "_NET_WM_STATE"),
              "a minimized window re-created (skip_taskbar) stays minimized (%r)" % prop(WIN, "_NET_WM_STATE"))
        state["picom"] = subprocess.Popen(["picom", "--config", "/dev/null", "--backend", "xrender",
                                           "--no-vsync", "--no-frame-pacing"],
                                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        go("picom")
    elif s == "picom":
        if not until(lambda: caps.window_transparent, "window_transparent to become True with picom"):
            return
        check(True, "picom running: window_transparent is True")
        w.transparent = True
        check(w.transparent is True, "transparent reads back True")
        check(prop(WIN, "_NET_WM_OPAQUE_REGION") == "", "transparent: no opaque region")
        check(prop(WIN, "_NET_WM_BYPASS_COMPOSITOR") == "2", "transparent: never bypass the compositor")
        w.transparent = False
        check(prop(WIN, "_NET_WM_OPAQUE_REGION") == "0, 0, 1024, 768", "opaque again: region back")
        check(prop(WIN, "_NET_WM_BYPASS_COMPOSITOR") == "1", "opaque again: SDL's bypass value")
        state["picom"].terminate()
        state["picom"].wait()
        go("no-picom")
    elif s == "no-picom":
        if not until(lambda: not caps.window_transparent, "window_transparent to become False without picom"):
            return
        try:
            w.transparent = True
            check(False, "transparent = True without a compositor raised")
        except RuntimeError as e:
            check(str(e) == caps.why("window_transparent"), "without picom it raises why(): %r" % str(e))
        os.kill(MARCO, signal.SIGTERM)
        go("no-wm")
    elif s == "no-wm":
        if not until(lambda: not caps.window_always_on_top and not caps.window_skip_taskbar,
                     "the WM capabilities to become False without marco"):
            return
        try:
            w.always_on_top = True
            check(False, "always_on_top = True without a WM raised")
        except RuntimeError as e:
            check(str(e) == caps.why("window_always_on_top"), "without marco it raises why(): %r" % str(e))
        state["logo"].kill()
        finish()

mcrfpy.Timer("tick", tick, 30)
'''

# Fullscreen asked for before the first frame is carried out when the window is first mapped.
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
    check(w.fullscreen is True, "after the first frame (marco) the window is fullscreen")
    check(tuple(w.resolution) == (1280, 800), "it fills the screen (%r)" % (tuple(w.resolution),))
    finish()
mcrfpy.Timer("fs", tick, 30)
'''

check = x.Checks()
with x.Display() as d:
    env = dict(d.env, GSETTINGS_BACKEND="memory")
    marco = subprocess.Popen(["marco", "--no-composite", "--sm-disable", "--no-keybindings"],
                             env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        deadline = time.monotonic() + 300  # ends a hang, never a slow run (tests/README.md)
        while time.monotonic() < deadline:
            r = subprocess.run(["xprop", "-root", "_NET_SUPPORTING_WM_CHECK"], env=env,
                               capture_output=True, text=True)
            if "window id" in r.stdout:
                break
            time.sleep(0.1)
        else:
            x.skip("marco did not start on the private Xvfb")
        st.collect(check, "fullscreen", *st.run_child(env, FULLSCREEN))
        st.collect(check, "wm", *st.run_child(env, CHILD,
                                              extra_env={"MCRF_TEST_MARCO_PID": str(marco.pid)}))
    finally:
        if marco.poll() is None:
            marco.kill()
            marco.wait()
        subprocess.run(["pkill", "-f", "picom --config /dev/null"], env=env)
check.finish()
