"""#731 B6: a window freed before its render surface is an error, never a use after free.

GameEngine::cleanup() reports a destroySurface() that failed and closes the window anyway, its
windows are freed before its render device, and a constructor that throws after createSurface()
never runs cleanup() at all. The SDL3 device kept the window its GL context was made on (and each
surface's window) by pointer, so the device's next current() and its destructor read a freed
platform window. It now keeps them by SDL_WindowID and resolves them when needed.

_mcrf_testhooks.window_gone_probe() makes a window and a device of its own (never the engine's),
the device's context on that window, then frees the window with its surface still there. On the
SDL3 backend:
  * acquireBackbuffer() on that surface raises DeviceError: its window has closed;
  * a texture (which needs the context) raises DeviceError: the context's window has closed;
  * after destroySurface() the context lives on a hidden window, and a texture uploads and reads
    back its pixels;
  * a second device whose home window was freed first is destroyed without touching it.
Under ASan (make sdl3-asan) the old code reported heap-use-after-free here. The SFML backend's one
window owns its own context, so it has no such case: the probe says so.

Hooks builds only (make hooks / make sdl3-hooks).
"""
import sys

import _mcrf_testhooks as hooks
import mcrfpy

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


r = hooks.window_gone_probe()
print("probe:", r)
if r["supported"]:
    check("surface's window has closed" in r["acquire_error"],
          "acquireBackbuffer raised: the surface's window has closed (%r)" % (r["acquire_error"],))
    check("window the GL context was made on has closed" in r["texture_error"],
          "a texture raised: the context's window has closed (%r)" % (r["texture_error"],))
    check(r["recovered"] is True, "after destroySurface a texture uploads and reads back")
    check(r["torn_down"] is True, "a device whose home window went first was destroyed")
else:
    check("SFML" in r["reason"], "only the SFML backend has no such case, and says why (%r)" % (r["reason"],))

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
