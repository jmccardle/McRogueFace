"""#749: Panels on the engine overlay (the developer tools) re-fit inside the window when it
is resized, always (no keep_inside to set), and when they come back to the overlay.

Driven through _mcrf_testhooks (a hooks build): window_resize(w, h) changes the headless
window's size and routes a Resized event through the engine's front door, as a window
system's resize does; panel_open() makes a native Panel on the overlay; console_state() reads
the developer console. The panel's resize_hook (the C++ twin of on_resize) counts changes.
"""
import sys

import _mcrf_testhooks as hooks
import mcrfpy
from mcrfpy import automation

errors = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


scene = mcrfpy.Scene("t749_overlay")
mcrfpy.current_scene = scene

hooks.panel_open(600, 500, 300, 200)
st = hooks.panel_state()
check((st["x"], st["y"], st["w"], st["h"]) == (600, 500, 300, 200), f"opened at (600, 500) 300x200: {st}")

# A larger window, or one the panel still fits: nothing moves.
hooks.window_resize(1200, 900)
hooks.window_resize(900, 700)
st = hooks.panel_state()
check((st["x"], st["y"], st["w"], st["h"]) == (600, 500, 300, 200) and st["resized"] == 0,
      f"a window it still fits in moves nothing: {st}")

# Smaller: moved back inside, the size kept.
hooks.window_resize(800, 600)
st = hooks.panel_state()
check((st["x"], st["y"], st["w"], st["h"]) == (500, 400, 300, 200), f"moved inside an 800x600 window: {st}")
check(st["resized"] == 0, "a move is not a resize")

# Smaller than the panel: at the top-left, shrunk to the window.
hooks.window_resize(250, 150)
st = hooks.panel_state()
check((st["x"], st["y"], st["w"], st["h"]) == (0, 0, 250, 150), f"shrunk to a 250x150 window: {st}")
check(st["resized"] == 1, f"the C++ resize_hook ran once: {st['resized']}")

# Smaller than its minimum: the top-left stays visible, the size stops at the minimum.
TH = st["title_height"]
hooks.window_resize(20, 20)
st = hooks.panel_state()
check((st["x"], st["y"]) == (0, 0) and st["h"] == 2 * TH and st["w"] >= 3 * TH,
      f"a window below the minimum: top-left kept, minimum size: {st}")
hooks.panel_remove()
hooks.window_resize(1024, 768)

# ---- the developer console: re-fits with the window, and on reopening -----------------------
mcrfpy.set_dev_console(True)


def toggle_console():
    automation.keyDown("`")
    automation.keyUp("`")


toggle_console()
c = hooks.console_state()["console"]
check(c and c["visible"] and c["size"][0] == 1024, f"the console opens window-wide: {c and c['size']}")
hooks.window_resize(700, 500)
c = hooks.console_state()["console"]
check(c["size"][0] == 700 and c["pos"] == (0.0, 0.0), f"the console re-fits a 700-wide window: {c['size']} at {c['pos']}")
toggle_console()   # focused -> hidden
c = hooks.console_state()["console"]
check(not c["visible"], "the console is hidden")
hooks.window_resize(500, 400)
toggle_console()
c = hooks.console_state()["console"]
check(c["visible"] and c["size"][0] == 500, f"a console reopened after the window shrank re-fits: {c['size']}")
check(c["size"][1] <= 400, f"and its height fits: {c['size']}")
toggle_console()
mcrfpy.set_dev_console(False)
hooks.window_resize(1024, 768)

if errors:
    print(f"FAIL: {len(errors)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
