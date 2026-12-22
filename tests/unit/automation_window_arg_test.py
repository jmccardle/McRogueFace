"""#732 S5a: every mcrfpy.automation function takes window= (keyword-only).

None, the default, is the main window; a mcrfpy.Window is that window: its events are routed
to it, as a real window's events are, and positions and sizes are its own. There is one window
in this version (mcrfpy.window), so window=mcrfpy.window must behave exactly as no window=:
the same callbacks with the same arguments, the same pointer, the same size, the same pixels.
Anything else is a TypeError, before anything is sent.

Headless; the screenshot comparison draws, so it needs a display (run_tests.py gives one).
"""
import os
import sys

import mcrfpy
from mcrfpy import automation as A

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


W = mcrfpy.window

# ---------------------------------------------------------------- a scene that records input
scene = mcrfpy.Scene("auto_window")
log = []
scene.on_key = lambda key, state: log.append(("key", key, state))
scene.on_text = lambda text: log.append(("text", text))
target = mcrfpy.Frame(pos=(100, 100), size=(200, 200), fill_color=(40, 90, 200))
target.on_click = lambda pos, button, action: log.append(("click", (pos.x, pos.y), button, action))
target.on_enter = lambda pos: log.append(("enter", (pos.x, pos.y)))
target.on_exit = lambda pos: log.append(("exit", (pos.x, pos.y)))
target.on_scroll = lambda pos, delta: log.append(("scroll", (pos.x, pos.y), (delta.x, delta.y)))
scene.children.append(target)
mcrfpy.current_scene = scene
W.on_focus = lambda: log.append(("focus",))
W.on_unfocus = lambda: log.append(("unfocus",))


def script(**win):
    """Every injector once, in an order that leaves the state where it started."""
    A.moveTo((150, 150), **win)
    A.moveRel((5, 5), **win)
    A.click((160, 160), **win)
    A.click(**win)                         # at the window's current position
    A.rightClick((170, 170), **win)
    A.middleClick((171, 171), **win)
    A.doubleClick((172, 172), **win)
    A.tripleClick((173, 173), **win)
    A.mouseDown((180, 180), **win)
    A.mouseUp((181, 181), **win)
    A.dragTo((190, 190), **win)
    A.dragRel((2, 2), **win)
    A.scroll(2, (150, 150), **win)
    A.scroll(-1, horizontal=True, **win)
    A.keyDown("a", **win)
    A.keyUp("a", **win)
    A.hotkey("shift", "b", **win)
    A.typewrite("Hi", **win)
    A.typeText("é", **win)
    A.mouseLeave(**win)
    A.loseFocus(**win)
    A.gainFocus(**win)
    A.moveTo((0, 0), **win)
    A.mouseLeave(**win)
    return (A.position(**win), A.size(**win), A.onScreen(10, 10, **win), A.onScreen((5000, 5), **win))


# ---------------------------------------------------------------- 1. the same events either way
log.clear()
ref_state = script()
ref_log = list(log)
for label, win in (("window=None", {"window": None}), ("window=mcrfpy.window", {"window": W})):
    log.clear()
    state = script(**win)
    check(log == ref_log, "%s: the same callbacks, in the same order, with the same arguments "
          "(%d events)" % (label, len(ref_log)))
    check(state == ref_state, "%s: position/size/onScreen agree: %r" % (label, state))
check(len(ref_log) > 30, "the script reached the scene (%d events)" % len(ref_log))
check(any(e[0] == "focus" for e in ref_log) and any(e[0] == "unfocus" for e in ref_log),
      "the focus injectors reached the window's on_focus / on_unfocus")

# ---------------------------------------------------------------- 2. the pointer is the window's
A.moveTo((42, 43), window=W)
p = A.position(window=W)
check((p.x, p.y) == (42, 43) and A.position() == p, "position(window=) is the window's pointer: %r" % (p,))
check(A.size(window=W) == A.size(), "size(window=) is the window's size")

# ---------------------------------------------------------------- 3. what window= refuses
def raises(exc, fn, *args, **kw):
    try:
        fn(*args, **kw)
    except exc as e:
        return str(e)
    return None


log.clear()
for bad in (0, "main", object(), scene):
    for name, fn, args in (("click", A.click, ((150, 150),)), ("keyDown", A.keyDown, ("a",)),
                           ("hotkey", A.hotkey, ("a", "b")), ("screenshot", A.screenshot, ("x.png",)),
                           ("position", A.position, ()), ("typeText", A.typeText, ("x",))):
        msg = raises(TypeError, fn, *args, window=bad)
        check(msg is not None and "mcrfpy.Window" in msg,
              "%s(window=%s) raises TypeError naming mcrfpy.Window" % (name, type(bad).__name__))
check(log == [], "a refused window= sends nothing (%r)" % log[:3])
check(not os.path.exists("x.png"), "a refused screenshot writes nothing")
check(raises(TypeError, A.position, W) is not None, "window is keyword-only (position(W) raises)")
check(raises(TypeError, A.hotkey, "a", foo=1) is not None, "hotkey() refuses other keywords")

# ---------------------------------------------------------------- 4. screenshot(window=)
if True:   # drawing needs a display (#451); run_tests.py gives every worker one
    ok_a = A.screenshot("auto_window_a.png")
    ok_b = A.screenshot("auto_window_b.png", window=W)
    with open("auto_window_a.png", "rb") as fa, open("auto_window_b.png", "rb") as fb:
        same = fa.read() == fb.read()
    check(ok_a and ok_b and same, "screenshot(window=mcrfpy.window) is the same image as screenshot()")
    raw = W.screenshot()
    check(isinstance(raw, bytes) and len(raw) == 1024 * 768 * 4, "Window.screenshot() captures its window")
    for f in ("auto_window_a.png", "auto_window_b.png"):
        os.unlink(f)

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
