"""docs/windows.md (#732 S1): every code fence runs, and does what the guide says it does.

Each ```python fence must sit directly under a `<!-- recipe: NAME -->` marker, and every marker
has a driver here (an unmarked fence, or a marker with no driver, fails). ask_first runs
headless in this process (the capability is False and the style untouched); then a windowed
child on a private Xvfb (no window manager) runs all three recipes as written: ask_first gets
why()'s text, pet_window sizes the window and puts it in the bottom-right corner of the work
area, and drag moves the window by a real XTEST drag of its handle (pointer moves one frame
apart). SKIPs the windowed part without Xvfb or xdotool.
"""
import os
import re
import sys
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mcrfpy  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent.parent
GUIDE = ROOT / "docs" / "windows.md"
MARKER_RE = re.compile(r"^<!-- recipe: (\w+) -->$")
DRIVERS = ("ask_first", "pet_window", "drag")

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def fences(path):
    lines = path.read_text(encoding="utf-8").splitlines()
    found = {}
    for i, line in enumerate(lines):
        if line == "```python":
            m = MARKER_RE.match(lines[i - 1]) if i else None
            if not m:
                failures.append(f"docs/windows.md line {i + 1}: a python fence with no recipe marker")
                continue
            end = next((j for j in range(i + 1, len(lines)) if lines[j] == "```"), None)
            if end is None:
                failures.append(f"docs/windows.md line {i + 1}: fence never closed")
                continue
            found[m.group(1)] = "\n".join(lines[i + 1:end]) + "\n"
        elif line.startswith("```") and line not in ("```", "```python"):
            failures.append(f"docs/windows.md line {i + 1}: only python fences are allowed ({line!r})")
    return found


recipes = fences(GUIDE)
check(sorted(recipes) == sorted(DRIVERS), "every recipe has a driver and every driver a recipe (%r)" % sorted(recipes))

# -- headless: ask_first ----------------------------------------------------------------------
ns = {"__name__": "__recipe__", "mcrfpy": mcrfpy}
exec(compile(recipes.get("ask_first", ""), "<ask_first>", "exec"), ns)
check(ns.get("note") == mcrfpy.capabilities.why("window_always_on_top") and "headless" in ns["note"],
      "ask_first headless: the note is why() (%r)" % ns.get("note"))
check(mcrfpy.window.always_on_top is False, "ask_first headless: always_on_top left alone")

# -- windowed: all three ----------------------------------------------------------------------
import _x11_input as x  # noqa: E402

if not all(__import__("shutil").which(t) for t in ("Xvfb", "xdotool", "xwininfo")):
    print("SKIP: the windowed recipes need Xvfb, xdotool and xwininfo")
else:
    CHILD = "RECIPES = %r\n" % (recipes,) + r'''
w = mcrfpy.window
def run(name):
    ns = {"__name__": "__recipe__", "mcrfpy": mcrfpy}
    exec(compile(RECIPES[name], "<" + name + ">", "exec"), ns)
    return ns

ns = run("ask_first")
log("ask_first", ns["note"] == mcrfpy.capabilities.why("window_always_on_top") and "window manager" in ns["note"])
run("pet_window")
log("pet", w.borderless, w.always_on_top, "%dx%d" % tuple(w.resolution), int(w.pos.x), int(w.pos.y))
drag = run("drag")
scene = mcrfpy.Scene("pet")
scene.children.append(drag["handle"])
mcrfpy.current_scene = scene
x0, y0 = int(w.pos.x), int(w.pos.y)
steps = [("mousemove", x0 + 10, y0 + 10), ("mousedown", 1), ("mousemove", x0 + 60, y0 - 40),
         ("mousemove", x0 + 60, y0 - 90), ("mouseup", 1)]
def tick(timer, runtime):
    if steps:
        xdo(*steps.pop(0))
        return
    timer.stop()
    log("dragged", int(w.pos.x) - x0, int(w.pos.y) - y0, info_abs())
    done()
def info_abs():
    out = subprocess.run(["xwininfo", "-id", WIN], capture_output=True, text=True).stdout
    vals = dict(l.strip().split(":", 1) for l in out.splitlines() if "Absolute upper-left" in l)
    return "%s,%s" % (vals["Absolute upper-left X"].strip(), vals["Absolute upper-left Y"].strip())
mcrfpy.Timer("drag", tick, 50)
'''
    with x.Display() as d:
        rc, lines, err = d.run_child(CHILD)
        ev = {e[0]: e[1:] for e in x.events(lines)}
        check(rc == 0 and "DONE" in lines, "the windowed child finished (rc=%r)" % (rc,))
        if rc != 0:
            print("  stderr tail: %r" % err[-1500:])
        check(ev.get("ask_first") == ("True",), "ask_first windowed, no WM: the note is why() (%r)" % (ev.get("ask_first"),))
        sw, sh = x.SCREEN
        expect = ("True", "False", "256x256", str(sw - 256 - 16), str(sh - 256 - 16))
        check(ev.get("pet") == expect, "pet_window: borderless, not on top (no WM), 256x256 in the "
              "bottom-right corner (%r)" % (ev.get("pet"),))
        x1, y1 = sw - 256 - 16 + 50, sh - 256 - 16 - 100
        check(ev.get("dragged") == ("50", "-100", "%d,%d" % (x1, y1)),
              "drag: the window followed the pointer by (+50, -100) (%r)" % (ev.get("dragged"),))

if failures:
    print("FAIL: %d" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
