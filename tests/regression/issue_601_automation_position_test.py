"""#601: automation mouse events land where they are sent, in game coordinates.

Windowed, on_click received the REAL cursor's position (under Xvfb: the window centre)
whatever position click()/mouseDown()/mouseUp()/scroll() were given:
PyScene::do_mouse_input asked sf::Mouse::getPosition() instead of reading the event. Hover
(on_enter/on_move) used the event, but treated it as window pixels, so with a
Window.game_resolution different from the window size it landed elsewhere; and
automation.position() (which click()/scroll() with no position, moveRel() and dragTo() start
from) reported the real cursor in window pixels.

Now every automation position is a game coordinate, the same in every mode: the event
carries it, the handlers receive it, and automation.position() / mcrfpy.mouse.pos report the
pointer the engine last saw (an injected event or a real one, which is mapped from window
pixels), in game coordinates.

Each case runs in a child engine, headless and windowed (the suite runs under Xvfb), with the
window size equal to the game resolution and with a smaller game resolution under each
scaling mode. The timeout is only a hang detector.
"""
import ast
import os
import shutil
import subprocess
import sys
import tempfile

DETECTOR_TIMEOUT = 20 * float(os.environ.get("MCRF_TIMEOUT_MULTIPLIER", "1"))
failures = []


def check(cond, msg, detail=""):
    print(("ok: " if cond else "FAIL: ") + msg + ("" if cond else detail))
    if not cond:
        failures.append(msg)


CHILD = r'''
import mcrfpy, sys
from mcrfpy import automation
RES, MODE = %r, %r
win = mcrfpy.Window.get()
if RES:
    win.game_resolution = RES
    win.scaling_mode = MODE
scene = mcrfpy.Scene("s601"); mcrfpy.current_scene = scene
log = []
f = mcrfpy.Frame(pos=(20, 20), size=(200, 150), fill_color=(255, 0, 0))
g = mcrfpy.Frame(pos=(260, 20), size=(40, 40), fill_color=(0, 255, 0))   # never pointed at
def rec(tag):
    return lambda *a: log.append((tag, (round(a[0].x), round(a[0].y))) + tuple(str(x) for x in a[1:]))
f.on_click = rec("click"); f.on_enter = rec("enter"); f.on_move = rec("move"); f.on_exit = rec("exit")
g.on_click = rec("g.click"); g.on_enter = rec("g.enter")
f.on_scroll = lambda p, d: log.append(("scroll", (round(p.x), round(p.y)), (d.x, d.y)))   # #730
scene.children.append(f); scene.children.append(g)
out = {"headless": mcrfpy.config.headless, "window": tuple(win.resolution)}
def take(name):
    out[name] = list(log); del log[:]
def pos():
    p = automation.position(); return (round(p.x), round(p.y))
automation.moveTo((30, 40)); take("moveTo"); out["position_after_moveTo"] = pos()
out["mouse_pos"] = (round(mcrfpy.mouse.pos.x), round(mcrfpy.mouse.pos.y))
automation.mouseDown((50, 60)); take("mouseDown")
automation.mouseUp((51, 61)); take("mouseUp")
automation.click((70, 80)); take("click")
automation.click(); take("click_here")
automation.rightClick((90, 100)); take("rightClick")
automation.scroll(2, (110, 120)); take("scroll")
automation.moveTo((100, 100)); del log[:]
automation.moveRel((5, -5)); take("moveRel"); out["position_after_moveRel"] = pos()
automation.dragTo((150, 130)); take("dragTo"); out["position_after_dragTo"] = pos()
automation.moveTo((400, 300)); take("moveTo_outside")
print("RESULT " + repr(out), flush=True)
sys.exit(0)
'''


def run(label, windowed, res=None, mode=None):
    tmp = tempfile.mkdtemp(prefix="mcrf601_", dir=os.getcwd())
    path = os.path.join(tmp, "child.py")
    with open(path, "w") as fh:
        fh.write(CHILD % (res, mode))
    cmd = [sys.executable] + ([] if windowed else ["--headless"]) + ["--exec", path]
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=DETECTOR_TIMEOUT,
                           stdin=subprocess.DEVNULL)
    except subprocess.TimeoutExpired:
        check(False, "%s: hung" % label)
        return
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    lines = [l for l in r.stdout.splitlines() if l.startswith("RESULT ")]
    detail = "\n--- stdout:\n" + r.stdout[-600:] + "\n--- stderr:\n" + r.stderr[-900:]
    if r.returncode != 0 or len(lines) != 1:
        check(False, "%s: child ran (rc=%d)" % (label, r.returncode), detail)
        return
    o = ast.literal_eval(lines[0][len("RESULT "):])

    check(o["headless"] == (not windowed), "%s: the child ran %s" % (label, "windowed" if windowed else "headless"))

    def eq(key, want):
        check(o[key] == want, "%s: %s -> %r (got %r)" % (label, key, want, o[key]))

    eq("moveTo", [("enter", (30, 40)), ("move", (30, 40))])
    eq("position_after_moveTo", (30, 40))
    eq("mouse_pos", (30, 40))
    eq("mouseDown", [("click", (50, 60), "LEFT", "PRESSED")])
    eq("mouseUp", [("click", (51, 61), "LEFT", "RELEASED")])
    eq("click", [("move", (70, 80)), ("click", (70, 80), "LEFT", "PRESSED"),
                 ("click", (70, 80), "LEFT", "RELEASED")])
    eq("click_here", [("move", (70, 80)), ("click", (70, 80), "LEFT", "PRESSED"),
                      ("click", (70, 80), "LEFT", "RELEASED")])
    eq("rightClick", [("move", (90, 100)), ("click", (90, 100), "RIGHT", "PRESSED"),
                      ("click", (90, 100), "RIGHT", "RELEASED")])
    eq("scroll", [("move", (110, 120)), ("scroll", (110, 120), (0.0, 2.0))])
    eq("moveRel", [("move", (105, 95))])
    eq("position_after_moveRel", (105, 95))
    eq("dragTo", [("click", (105, 95), "LEFT", "PRESSED"), ("move", (150, 130)),
                  ("click", (150, 130), "LEFT", "RELEASED")])
    eq("position_after_dragTo", (150, 130))
    eq("moveTo_outside", [("exit", (400, 300))])


for windowed in (False, True):
    m = "windowed" if windowed else "headless"
    run("%s, window = game resolution" % m, windowed)
    for mode in ("fit", "stretch", "center"):
        run("%s, game_resolution 640x400, %s" % (m, mode), windowed, (640, 400), mode)

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
