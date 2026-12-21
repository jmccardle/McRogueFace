"""#731 T5: reading a render target that cannot be read raises DeviceError; never a black image.

The web shim (SDL2Renderer) answered a read of an incomplete framebuffer with a black image, so
a screenshot or Sprite(snapshot=) of a lost target "succeeded" with nothing in it. The SDL3
device reads a target through its framebuffer and checks it first (Sdl3Device::readFramebuffer).

_mcrf_testhooks.read_unreadable_target_probe() draws a target, has the backend take its storage
away (its texture redefined as 0x0, so the framebuffer is incomplete), reads it through the
device, and then draws and reads a new target. On the SDL3 backend:
  * the read raises DeviceError, saying the framebuffer cannot be read;
  * the device still works after it.
A backend that cannot make such a target says so (supported False); the SDL3 backend, the only
one a hooks build has, must make one, so that is a failure here.

Hooks builds only (make hooks).
"""
import sys

import _mcrf_testhooks as hooks
import mcrfpy

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


r = hooks.read_unreadable_target_probe()
print("probe:", r)
if r["supported"]:
    check(r["raised"] is True, "the read raised DeviceError (raised=%r, black=%r)" % (r["raised"], r["black"]))
    check(r["black"] is None, "no image came back (black=%r)" % (r["black"],))
    check(isinstance(r["error"], str) and "cannot be read" in r["error"],
          "the error says the framebuffer cannot be read (%r)" % (r["error"],))
    check(r["device_ok_after"] is True, "a target drawn and read after it has its pixels")
else:
    check(False, "the backend makes an unreadable target (it says it cannot: %r)" % (r["reason"],))

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
