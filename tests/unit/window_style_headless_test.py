"""#732 S1: window styles and mcrfpy.capabilities, headless.

Headless (Q10) every style is stored and read back, nothing raises, and every window_*
capability is False with a reason that says why. The capability object: one instance, no
constructor, flat boolean attributes, why(), report(); unknown names raise AttributeError.
"""
import os
import sys
import mcrfpy

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)
        print("FAIL: " + msg)


def raises(exc, fn):
    try:
        fn()
    except exc:
        return True
    except Exception as e:  # noqa: BLE001
        print("  (raised %s: %s)" % (type(e).__name__, e))
        return False
    return False


w = mcrfpy.window

# -- styles: defaults, round trips, types --------------------------------------------------
defaults = {"borderless": False, "transparent": False, "always_on_top": False,
            "skip_taskbar": False, "focusable": True, "visible": True}
for name, default in defaults.items():
    check(getattr(w, name) is default, "%s defaults to %r (got %r)" % (name, default, getattr(w, name)))
    setattr(w, name, not default)
    check(getattr(w, name) is (not default), "%s reads back %r headless" % (name, not default))
    setattr(w, name, default)
    check(getattr(w, name) is default, "%s reads back %r again" % (name, default))
    check(raises(TypeError, lambda: setattr(w, name, 1)), "%s = 1 raises TypeError" % name)
    check(raises(TypeError, lambda: setattr(w, name, None)), "%s = None raises TypeError" % name)

# A style the (absent) platform could not honour is still only stored headless: no raise.
w.always_on_top = True
w.transparent = True
w.focusable = False
check(w.always_on_top and w.transparent and not w.focusable, "headless stores styles without raising")
w.always_on_top = False
w.transparent = False
w.focusable = True

# show()/hide() are visible = True/False
w.hide()
check(w.visible is False, "hide() makes visible False")
w.show()
check(w.visible is True, "show() makes visible True")

# pos: a Vector, settable from a tuple or a Vector, rounded to whole desktop coordinates
check(isinstance(w.pos, mcrfpy.Vector) and (w.pos.x, w.pos.y) == (0, 0), "pos defaults to (0, 0)")
w.pos = (120, 45)
check((w.pos.x, w.pos.y) == (120, 45), "pos reads back (120, 45)")
w.pos = mcrfpy.Vector(7.6, -3.2)
check((w.pos.x, w.pos.y) == (8, -3), "pos rounds to whole coordinates (got %r)" % (w.pos,))
check(raises(TypeError, lambda: setattr(w, "pos", "far")), "pos = 'far' raises TypeError")
check(raises(ValueError, lambda: setattr(w, "pos", (float("nan"), 0))), "pos = (nan, 0) raises ValueError")
w.pos = (0, 0)

check(w.work_area is None, "work_area is None headless")
check(raises(AttributeError, lambda: setattr(w, "work_area", (0, 0, 1, 1))), "work_area is read-only")
check(mcrfpy.mouse.desktop_pos is None, "mouse.desktop_pos is None headless")

# -- capabilities ---------------------------------------------------------------------------
caps = mcrfpy.capabilities
check(isinstance(caps, mcrfpy.Capabilities), "mcrfpy.capabilities is a Capabilities")
check(raises(TypeError, mcrfpy.Capabilities), "Capabilities() cannot be constructed")
check(mcrfpy.capabilities is caps, "one object")

BOOLS = ["window_transparent", "window_borderless", "window_always_on_top", "window_skip_taskbar",
         "window_unfocusable", "window_position", "desktop_pointer", "window_click_through", "multiple_windows",
         "tray", "global_hotkey", "global_hotkey_release", "rasterizer", "shaders",
         "render_targets", "audio_device", "threads", "processes"]
for name in BOOLS:
    value = getattr(caps, name)
    why = caps.why(name)
    check(isinstance(value, bool), "%s is a bool" % name)
    check(isinstance(why, str), "why(%s) is a str" % name)
    check((why == "") == value, "why(%s) is '' exactly when it is True (%r, %r)" % (name, value, why))
    if not value:
        check(why.startswith(name + " is not available: "), "why(%s) names it: %r" % (name, why))
    check(raises(AttributeError, lambda: setattr(caps, name, True)), "%s is read-only" % name)

for name in BOOLS[:7]:
    check(getattr(caps, name) is False, "%s is False headless" % name)
    check("headless" in caps.why(name), "why(%s) says headless: %r" % (name, caps.why(name)))
check(caps.tray is False and "headless" in caps.why("tray"),
      "tray is False headless, saying so: %r" % caps.why("tray"))   # #732 S4a
for name in ("window_click_through", "multiple_windows", "global_hotkey",
             "global_hotkey_release"):
    check("not built yet" in caps.why(name), "%s: not built yet (%r)" % (name, caps.why(name)))
check(caps.threads is True and caps.processes is True, "threads and processes on desktop")
check(caps.audio_device is False and "audio is off" in caps.why("audio_device"),
      "audio_device is False headless (audio off): %r" % caps.why("audio_device"))

check(caps.platform == "linux", "platform is 'linux' (%r)" % caps.platform)
check(caps.backend == "sdl3", "backend is 'sdl3' (%r)" % caps.backend)
check(caps.video_driver in (None, "x11", "wayland"), "video_driver %r" % caps.video_driver)
check(caps.renderer is None or caps.renderer.startswith("OpenGL"), "renderer %r" % caps.renderer)
check((caps.renderer is None) == (not caps.rasterizer), "renderer is None exactly without a rasterizer")

check(raises(AttributeError, lambda: caps.window_teleport), "an unknown attribute raises AttributeError")
check(raises(AttributeError, lambda: caps.why("window_teleport")), "why(unknown) raises AttributeError")
check(raises(AttributeError, lambda: caps.why("platform")), "why() of a value, not a capability, raises")
check(raises(TypeError, lambda: caps.why(5)), "why(5) raises TypeError")

report = caps.report()
check(isinstance(report, str) and report.startswith("McRogueFace "), "report() is the text")
names_in_report = [line.split()[0] for line in report.splitlines()[1:]]
check(names_in_report == ["platform", "backend", "video_driver", "renderer"] + BOOLS,
      "report() lists exactly the values and the capabilities, in order: %r" % names_in_report)
for line in report.splitlines()[5:]:
    name, rest = line.split(None, 1)
    check(rest == "yes" if getattr(caps, name) else rest == "no: " + caps.why(name).split(": ", 1)[1],
          "report line for %s matches why(): %r" % (name, line))

# Every capability attribute is in the report and vice versa (C++ table and getsetters agree).
attrs = sorted(n for n in dir(caps) if not n.startswith("_") and n not in ("why", "report"))
check(attrs == sorted(["platform", "backend", "video_driver", "renderer"] + BOOLS),
      "the attributes are exactly the report's names: %r" % attrs)

# audio_device means "sound is heard": SDL's dummy driver (the suite's) has no speaker.
import subprocess  # noqa: E402
r = subprocess.run([sys.executable, "--headless", "--audio-on", "-c",
                    "import mcrfpy; c = mcrfpy.capabilities; print(c.audio_device, c.why('audio_device'))"],
                   env=dict(os.environ, SDL_AUDIO_DRIVER="dummy"), capture_output=True, text=True, timeout=60)
check(r.returncode == 0 and r.stdout.startswith("False audio_device is not available: SDL's 'dummy' audio driver"),
      "--audio-on on SDL's dummy driver: audio_device False, naming it (%r %r)" % (r.stdout, r.stderr[-300:]))

# Off the device thread: a thread without mcrfpy.lock() is refused (RuntimeError naming the lock).
import threading  # noqa: E402
seen = {}
def off_thread():
    for key, fn in (("cap", lambda: caps.window_borderless), ("why", lambda: caps.why("rasterizer")),
                    ("style", lambda: setattr(mcrfpy.window, "borderless", True))):
        try:
            fn()
            seen[key] = "no raise"
        except RuntimeError as e:
            seen[key] = str(e)
t = threading.Thread(target=off_thread)
t.start()
t.join()
for key in ("cap", "why"):
    check("mcrfpy.lock()" in seen.get(key, ""), "%s off the device thread without the lock raises: %r" % (key, seen.get(key)))
# headless a style is only stored: no window, nothing for the device thread to do
check(seen.get("style") == "no raise", "a headless style set from a thread is only stored (%r)" % seen.get("style"))
mcrfpy.window.borderless = False

if failures:
    print("FAIL: %d" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
