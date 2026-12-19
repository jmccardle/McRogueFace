"""#730 (native console, the done-when test): the developer tools are invisible to the game.

The console and the explorer live on the engine overlay, never in a scene. With them open:
  * scene.children, mcrfpy.find / find_all (every name and "*"), mcrfpy.scenes, scene.focused,
    mcrfpy.mouse.capture, mcrfpy.timers and mcrfpy.animations are what they were;
  * automation.screenshot() and window.screenshot() are byte for byte what they were (the hooks
    half, devtools_native_test.py, shows the window itself does differ: not vacuous);
  * a click and a wheel notch on a tool reach no scene drawable; beside it they arrive, and
    moving onto a tool gives the scene's frame its on_exit;
  * a key held for the game before the console opens is no longer held (#613);
  * `--screenshot` with an --exec script that opens the console writes the same image as one
    that does not.
Headless with set_dev_console(True), driven by automation inside a Timer callback.
"""
import os
import subprocess
import sys
import tempfile

import mcrfpy
from mcrfpy import automation

errors = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


def tap(name):
    automation.keyDown(name)
    automation.keyUp(name)


res = mcrfpy.window.resolution
W, H = int(res[0]), int(res[1])
scene = mcrfpy.Scene("absence730")
events = []
bg = mcrfpy.Frame(pos=(0, 0), size=(W, H), fill_color=(20, 30, 40, 255), name="bg")
bg.on_click = lambda pos, b, a: events.append(("click", a.name)) or True
bg.on_scroll = lambda pos, d: events.append(("scroll",)) or True
bg.on_enter = lambda pos: events.append(("enter",))
bg.on_exit = lambda pos: events.append(("exit",))
for i, name in enumerate(("f_a", "f_b", "f_c")):
    f = mcrfpy.Frame(pos=(40 + 120 * i, 400), size=(100, 100), fill_color=(200, 50 * i, 90, 255), name=name)
    bg.children.append(f)
scene.children.append(bg)
other = mcrfpy.Scene("absence730_other")
other.children.append(mcrfpy.Caption(text="other", pos=(5, 5), name="cap"))
mcrfpy.current_scene = scene
mcrfpy.set_dev_console(True)

tmp = tempfile.mkdtemp(prefix="absence730_", dir=os.getcwd())


def state():
    names = ("bg", "f_a", "f_b", "f_c", "cap", "Console", "Explorer", "Editor")
    return {
        "children": [d.name for d in scene.children],
        "bg_children": [d.name for d in bg.children],
        "find": {n: mcrfpy.find(n) for n in names},
        "find_all": [d.name for d in mcrfpy.find_all("*")],
        "scenes": sorted(s.name for s in mcrfpy.scenes),
        "focused": scene.focused,
        "capture": mcrfpy.mouse.capture,
        "timers": len(mcrfpy.timers),
        "animations": len(mcrfpy.animations),
    }


def shots(tag):
    a = os.path.join(tmp, f"auto_{tag}.png")
    automation.screenshot(a)
    with open(a, "rb") as fh:
        auto = fh.read()
    return auto, mcrfpy.window.screenshot()


before = state()
shots_before = shots("before")
r = {}


def scenario(timer, runtime):
    timer.stop()
    r["timers0"] = len(mcrfpy.timers)          # this Timer included
    automation.keyDown("d")
    r["held_before"] = mcrfpy.Key.D in mcrfpy.keyboard.pressed
    tap("`")                                   # the console, focused
    r["held_after"] = sorted(k.name for k in mcrfpy.keyboard.pressed)
    automation.keyUp("d")
    tap("f4")                                  # the explorer, focused
    r["state"] = state()
    r["shots"] = shots("open")
    del events[:]
    # Hit-testing: the console is (0, 0, W, 0.4H); the explorer is (W-360, 10, 350, 0.6H).
    automation.moveTo((300, H - 100))          # beside the tools: over bg
    r["enter"] = list(events)
    del events[:]
    automation.moveTo((300, 100))              # onto the console
    r["exit"] = list(events)
    del events[:]
    automation.click((300, 100))               # on the console
    automation.scroll(1, (300, 100))
    automation.click((W - 200, int(H * 0.5)))  # on the explorer
    automation.scroll(-1, (W - 200, int(H * 0.5)))
    r["on_tools"] = list(events)
    del events[:]
    automation.click((300, H - 100))           # beside them
    automation.scroll(1, (300, H - 100))
    r["beside"] = list(events)
    r["state_after"] = state()
    tap("`")                                   # focus the console (the click took the focus away)
    tap("`")                                   # close it
    tap("f4")
    tap("f4")
    r["done"] = True


mcrfpy.Timer("absence730_go", scenario, 10)
for _ in range(10):
    mcrfpy.step(0.02)
    if r.get("done"):
        break

check(r.get("done"), "the scenario ran")
check(r["held_before"] and r["held_after"] == [], f"a key held before the console opened is not held after: {r['held_after']}")
for key, value in before.items():
    if key in ("timers",):
        continue
    check(r["state"][key] == value, f"{key} is unchanged with the tools open: {r['state'][key]!r} vs {value!r}")
check(r["state"]["timers"] == r["timers0"], f"the tools made no Timer: {r['state']['timers']} vs {r['timers0']}")
check(all(r["state"]["find"][n] is None for n in ("Console", "Explorer", "Editor")), "find() never returns a tool panel")
check(r["shots"][0] == shots_before[0], "automation.screenshot() is byte for byte the same with the tools open")
check(r["shots"][1] == shots_before[1], "window.screenshot() is byte for byte the same with the tools open")
check(r["enter"] == [("enter",)], f"moving beside the tools enters bg: {r['enter']}")
check(r["exit"] == [("exit",)], f"moving onto the console gives bg its on_exit: {r['exit']}")
check(r["on_tools"] == [], f"clicks and wheel notches on the tools reach no scene drawable: {r['on_tools']}")
check(r["beside"] == [("enter",), ("click", "PRESSED"), ("click", "RELEASED"), ("scroll",)],
      f"beside the tools they arrive: {r['beside']}")
for key in ("children", "find_all", "scenes", "focused", "capture", "animations"):
    check(r["state_after"][key] == before[key], f"{key} is unchanged after using the tools")

# ---- --screenshot: an --exec script that opens the console writes the same image -----------------
CHILD = r'''
import mcrfpy
from mcrfpy import automation
s = mcrfpy.Scene("shot730")
s.children.append(mcrfpy.Frame(pos=(10, 10), size=(300, 200), fill_color=(200, 40, 40, 255)))
keys = []
s.on_key = lambda k, st: keys.append(k.name)
mcrfpy.current_scene = s
mcrfpy.set_dev_console(True)
if OPEN:
    automation.keyDown("`"); automation.keyUp("`")
    automation.typewrite("1 + 1\n")
automation.keyDown("x"); automation.keyUp("x")
print("KEYS", keys, flush=True)   # the console took X: it is open
'''
images = []
for open_it in (False, True):
    script = os.path.join(tmp, f"shot_{int(open_it)}.py")
    png = os.path.join(tmp, f"shot_{int(open_it)}.png")
    with open(script, "w") as fh:
        fh.write(CHILD.replace("OPEN", repr(open_it)))
    p = subprocess.run([sys.executable, "--headless", "--screenshot", png, "--exec", script], capture_output=True,
                       text=True, timeout=60, cwd=tmp, stdin=subprocess.DEVNULL)
    check(p.returncode == 0 and os.path.exists(png), f"--screenshot ran (open={open_it}): {p.returncode} {p.stderr[-300:]}")
    want = "KEYS []" if open_it else "KEYS ['X', 'X']"
    check(want in p.stdout, f"the console is {'open' if open_it else 'closed'} in that child: {p.stdout[-200:]!r}")
    images.append(open(png, "rb").read() if os.path.exists(png) else b"")
check(images[0] == images[1] and images[0], "--screenshot writes the same image whether the console is open or not")

if errors:
    print(f"FAIL: {len(errors)} check(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
