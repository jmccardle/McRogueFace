"""#730 (native console): the scene explorer's native state, read through _mcrf_testhooks.

console_state()["explorer"] reports the rows (the model through the view's expansion), the view's
row count, the detail text, the cell size and the tree's rect; never a wrapper. Covers: the
console's explorer button, the scene count in the title, no tool panel in the tree, first
geometry, the detail (a raising __repr__ as text, a C++ description for an unwrapped part), the
check box, right-click activation binding _x (D7), refresh and the auto refresh (D6), the close
button, and no wrapper for any tool part. Split from devtools_native_test.py to keep each under
the suite's per-test timeout.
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


def st():
    return hooks.console_state()


def con():
    return hooks.console_state()["console"]


def tap(name):
    automation.keyDown(name)
    automation.keyUp(name)


def grave():
    tap("`")


def click_rect(rect, dx=0.5, dy=0.5):
    x, y, w, h = rect
    automation.click((x + w * dx, y + h * dy))


mcrfpy.set_dev_console(True)
timers_before = len(mcrfpy.timers)

class Grumpy(mcrfpy.Frame):
    def __repr__(self):
        raise ValueError("no repr for you")


xs = mcrfpy.Scene("x730_scene")
grumpy = Grumpy(pos=(5, 5), size=(20, 20), name="grumpy")
xs.children.append(grumpy)
xs.children.append(mcrfpy.Panel(pos=(100, 100), size=(200, 120), title="userpanel"))
mcrfpy.current_scene = xs
xr = {}


def rows():
    """The model's rows through the view's expansion (live; the view shows them after a refresh)."""
    return st()["explorer"]["rows"]


def row_index(label):
    return next(i for i, r in enumerate(rows()) if r[1] == label)


def click_row(i, button="left", on_check=False):
    x, y, w, h = st()["explorer"]["tree_rect"]
    cw, rh = st()["explorer"]["cell"]
    depth = rows()[i][0]
    px = x + (depth * 2 + 2.5) * cw if on_check else x + w * 0.7   # the check box: after indent + expander
    automation.click((px, y + rh * (i + 0.5)), button=button)


def explorer_scenario(timer, runtime):
    timer.stop()
    grave()                                              # the console, for the ≡ button
    click_rect(st()["buttons"]["console:\u2261"])
    x = st()["explorer"]
    check(x["visible"] and not x["focused"] and con()["focus"] == "input",
          f"the console's explorer button opens the explorer, the focus stays: {x['focused']}")
    labels = [r[1] for r in x["rows"]]
    nscenes = len([r for r in x["rows"] if r[0] == 0])
    want = f"Explorer: {nscenes} scene" + ("" if nscenes == 1 else "s")   # one scene since #755's bootstrap left the tree
    check(x["title"] == want, f"the scene count is in the title: {x['title']}")
    check(not any(l in ("Console", "Editor") or "Explorer" in l for l in labels) and all("Console" not in l for l in labels),
          "no tool panel is in the tree")
    check('Frame "grumpy"' in labels and any(l.startswith("Panel") for l in labels), f"the scene's drawables are rows: {labels}")
    res = mcrfpy.window.resolution
    check(x["pos"] == (res[0] - 360, 10) and x["size"][0] == 350, f"first geometry: {x['pos']} {x['size']}")
    # selection -> detail
    click_row(row_index('Frame "grumpy"'))
    d = st()["explorer"]["detail"]
    check("repr raised ValueError" in d and "no repr for you" in d, f"a raising __repr__ shows as text: {d!r}")
    check(st()["explorer"]["focused"], "a click on a row focuses the explorer")
    click_row(next(i for i, r in enumerate(rows()) if r[1].startswith("Panel")))
    tap("right")                                         # expand the Panel: its parts
    part = next(i for i, r in enumerate(rows()) if r[0] == 2)   # a Panel part: C++ only
    click_row(part)
    d = st()["explorer"]["detail"]
    check("0x" in d and "pos=(" in d, f"a drawable with no wrapper: the C++ description: {d!r}")
    check(st()["wrappers"] == 0, "selecting rows made no wrapper for a tool part")
    # the check box
    gi = row_index('Frame "grumpy"')
    click_row(gi, on_check=True)
    check(grumpy.visible is False, "a click on the check box hides the drawable")
    click_row(gi, on_check=True)
    check(grumpy.visible is True, "and shows it")
    # right click activates: _x
    click_row(gi, button="right")
    import __main__
    check(getattr(__main__, "_x", None) is grumpy, "a right click on a drawable row binds _x")
    check("_x = <repr raised ValueError" in con()["log"], f"and echoes it in the console: {con()['log'][-200:]!r}")
    # refresh: ↻ shows a new drawable; auto refresh is on
    xs.children.append(mcrfpy.Frame(pos=(0, 0), size=(5, 5), name="late"))
    click_rect(st()["buttons"]["explorer:\u21bb"])
    check('Frame "late"' in [r[1] for r in rows()], "the refresh button re-reads the tree")
    check(st()["explorer"]["auto"] is True, "auto refresh starts on")
    click_rect(st()["buttons"]["explorer:\u2611"])
    check(st()["explorer"]["auto"] is False, "the auto button turns it off")
    xr["view_rows"] = st()["explorer"]["view_rows"]
    xs.children.append(mcrfpy.Frame(pos=(0, 0), size=(5, 5), name="later"))
    xr["phase1"] = True


def explorer_scenario2(timer, runtime):
    timer.stop()
    check(st()["explorer"]["view_rows"] == xr["view_rows"],
          f"with auto refresh off, the tree waits for the button: {st()['explorer']['view_rows']} rows, was {xr['view_rows']}")
    click_rect(st()["buttons"]["explorer:\u2611"])
    check(st()["explorer"]["auto"] is True, "and on again")
    xs.children.append(mcrfpy.Frame(pos=(0, 0), size=(5, 5), name="latest"))
    xr["phase2"] = True


def explorer_scenario3(timer, runtime):
    timer.stop()
    check(st()["explorer"]["view_rows"] == xr["view_rows"] + 2,
          f"with auto refresh on, new drawables appear within a second: {st()['explorer']['view_rows']} rows, was {xr['view_rows']}")
    click_rect(st()["buttons"]["explorer:\u2715"])
    check(not st()["explorer"]["visible"], "the close button hides the explorer")
    check(st()["ticking"] is st()["console"]["visible"], "the clock ticks only while a tool is shown")
    check(st()["wrappers"] == 0, "no tool part has a wrapper")
    xr["done"] = True


mcrfpy.Timer("t730_x1", explorer_scenario, 10)
for _ in range(5):
    mcrfpy.step(0.02)
    if xr.get("phase1"):
        break
mcrfpy.Timer("t730_x2", explorer_scenario2, 700)
for _ in range(60):
    mcrfpy.step(0.05)
    if xr.get("phase2"):
        break
mcrfpy.Timer("t730_x3", explorer_scenario3, 1200)
for _ in range(60):
    mcrfpy.step(0.05)
    if xr.get("done"):
        break
check(xr.get("done"), "the explorer scenario ran to the end")
check(len(mcrfpy.timers) == timers_before, "the explorer made no Timer")

if errors:
    print(f"FAIL: {len(errors)} check(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
