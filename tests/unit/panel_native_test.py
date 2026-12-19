"""#730: the Panel class on the engine overlay, a native panel no Python code can reach.

Driven through the _mcrf_testhooks module (a build with -DMCRF_TEST_HOOKS=ON; tests/run_tests.py
runs this file only on one): window pixels in, panel state out, and no Python wrapper is ever
made for the native panel or its parts.
"""
import sys

import _mcrf_testhooks
import mcrfpy
from mcrfpy import automation

errors = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


# ---- the same class on the engine overlay (native, window pixels) ----------------------------
sc2 = mcrfpy.Scene("t730_panel_overlay")
mcrfpy.current_scene = sc2
game_clicks = []
under = mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=(0, 0, 0, 0))
under.on_click = lambda pos, b, a: game_clicks.append(b)
sc2.children.append(under)
probe = _mcrf_testhooks
probe.panel_open(200, 200, 300, 200)
st = probe.panel_state()
th = st["title_height"]
check(st["visible"] and not st["minimized"] and not st["focus_within"], f"overlay panel opened: {st}")
automation.click((220, 200 + th / 2))
st = probe.panel_state()
check(st["focus_within"] and st["target_focused"], f"overlay: a title-bar click focuses its target: {st}")
check(game_clicks == [], "the overlay took the click, not the game")
automation.typewrite("ok")
check(probe.panel_state()["target_text"] == "ok", "overlay: keys go to the native target")
automation.mouseDown((220, 200 + th / 2))
automation.moveTo((-500, -500))
automation.mouseUp()
st = probe.panel_state()
check(st["x"] > -300 and st["y"] >= 0, f"overlay: a drag is clamped so the title bar stays reachable: {st}")
automation.mouseDown((st["x"] + 20, st["y"] + th / 2))
automation.moveTo((320, 300 + th / 2))
automation.mouseUp()
st = probe.panel_state()
check((st["x"], st["y"]) == (300, 300), f"overlay: dragged to (300, 300): {st}")
automation.click((320, 300 + th / 2), button="right")
check(probe.panel_state()["minimized"], "overlay: right click minimizes")
automation.click((320, 300 + th / 2), button="right")
check(not probe.panel_state()["minimized"], "overlay: and restores")
automation.click((300 + 300 - 6, 300 + th / 2))
check(not probe.panel_state()["visible"], "overlay: the close button hides it (no close hook)")
check(probe.panel_wrappers() == 0, "overlay: no Python wrapper was made for the native panel or its parts")
probe.panel_remove()

if errors:
    print(f"FAIL: {len(errors)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
