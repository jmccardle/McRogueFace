"""Regression test for #730 (step 6): the wheel is its own event, on_scroll(pos, delta).

The wheel used to arrive as on_click(pos, MouseButton.SCROLL_*, PRESSED), found by the Click
hit-test. Now it reaches only on_scroll (property, or subclass method) on the Scroll hit path:
a drawable is a scroll target only if it handles scroll (per-kind opacity), and the event
bubbles from the target up through its ancestors until a handler returns something truthy.
The wheel never captures the mouse and never moves hover. MouseButton has no SCROLL_* members.

Fails at 90ae971b because: on_scroll does not exist (no drawable has the property); the wheel
reached on_click with SCROLL_UP/SCROLL_DOWN; MouseButton had SCROLL_UP/DOWN/LEFT/RIGHT; the
wheel was hit-tested as a click, so a click-only drawable on top took it; automation.scroll's
horizontal sign was SFML's (positive = left).
"""
import io
import sys
import mcrfpy
from mcrfpy import automation

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def fresh(name):
    s = mcrfpy.Scene(name)
    s.activate()
    automation.moveTo((799, 599))
    return s


def v(p):
    return (round(p.x, 3), round(p.y, 3))


log = []


def scroller(name, ret=None):
    def on_scroll(pos, delta):
        log.append((name, v(pos), v(delta)))
        return ret
    return on_scroll


def clicker(name, ret=True):
    def on_click(pos, button, state):
        log.append((name, "click", button, state))
        return ret
    return on_click


# --- MouseButton has no wheel members --------------------------------------------------------------
B = mcrfpy.MouseButton
check([m.name for m in B] == ["LEFT", "RIGHT", "MIDDLE", "X1", "X2"],
      f"MouseButton is the five buttons only (got {[m.name for m in B]})")
for name in ("SCROLL_UP", "SCROLL_DOWN", "SCROLL_LEFT", "SCROLL_RIGHT"):
    check(not hasattr(B, name), f"MouseButton.{name} is gone")
for value in (10, 11, 12, 13):
    try:
        B(value)
        check(False, f"MouseButton({value}) raises")
    except ValueError:
        check(True, f"MouseButton({value}) raises ValueError")

# --- the property, its argument types, sign and magnitude -----------------------------------------------
s = fresh("s730_basic")
f = mcrfpy.Frame(pos=(100, 100), size=(100, 100))
check(f.on_scroll is None, "on_scroll defaults to None")
f.on_scroll = scroller("f")
check(callable(f.on_scroll), "on_scroll reads back the callable")
f.on_click = clicker("f")
s.children.append(f)
got = []
f.on_scroll = lambda pos, delta: got.append((type(pos).__name__, type(delta).__name__,
                                             type(delta.x).__name__))
automation.scroll(1, (150, 150))
check(got == [("Vector", "Vector", "float")], f"on_scroll gets (Vector, Vector of float) (got {got})")
f.on_scroll = scroller("f")
log.clear()
automation.scroll(1, (150, 160))
automation.scroll(-3, (150, 160))
automation.scroll(2, (150, 160), horizontal=True)
automation.scroll(-1, (150, 160), horizontal=True)
check(log == [("f", (150, 160), (0, 1)), ("f", (150, 160), (0, -3)),
              ("f", (150, 160), (2, 0)), ("f", (150, 160), (-1, 0))],
      f"delta: +y up, +x right, magnitude kept, one axis per event (got {log})")
check(all(e[1] != "click" for e in log), "the wheel never reaches on_click")
f.on_scroll = None
check(f.on_scroll is None, "on_scroll = None clears it")
log.clear()
automation.scroll(1, (150, 150))
check(log == [], f"no on_scroll: the wheel reaches nobody, on_click included (got {log})")
try:
    f.on_scroll = 5
    check(False, "a non-callable on_scroll raises TypeError")
except TypeError:
    check(True, "a non-callable on_scroll raises TypeError")

# --- bubbling and the truthy rule ---------------------------------------------------------------------
s = fresh("s730_bubble")
outer = mcrfpy.Frame(pos=(0, 0), size=(400, 400))
mid = mcrfpy.Frame(pos=(50, 50), size=(200, 200))
inner = mcrfpy.Frame(pos=(50, 50), size=(50, 50))
outer.children.append(mid)
mid.children.append(inner)
s.children.append(outer)
for ret_inner, ret_mid, want in ((None, None, ["inner", "mid", "outer"]),
                                 (False, None, ["inner", "mid", "outer"]),
                                 (0, True, ["inner", "mid"]),
                                 (True, None, ["inner"]),
                                 ("yes", None, ["inner"])):
    inner.on_scroll = scroller("inner", ret_inner)
    mid.on_scroll = scroller("mid", ret_mid)
    outer.on_scroll = scroller("outer", True)
    log.clear()
    automation.scroll(1, (120, 120))
    check([e[0] for e in log] == want, f"inner returns {ret_inner!r}, mid {ret_mid!r}: {want} (got {log})")
mid.on_scroll = None
inner.on_scroll = scroller("inner", None)
log.clear()
automation.scroll(1, (120, 120))
check([e[0] for e in log] == ["inner", "outer"], f"a handler-less ancestor is skipped (got {log})")
check(log[0][1] == (120, 120) and log[1][1] == (120, 120), "every handler gets the game position")


class Wheel(mcrfpy.Frame):
    def on_scroll(self, pos, delta):
        log.append(("method", v(pos), v(delta)))
        return True


s = fresh("s730_method")
w = Wheel(pos=(0, 0), size=(100, 100))
under = mcrfpy.Frame(pos=(0, 0), size=(100, 100))
under.on_scroll = scroller("under")
s.children.append(under)
s.children.append(w)
log.clear()
automation.scroll(-2, (10, 10))
check(log == [("method", (10, 10), (0, -2))], f"a subclass method is a scroll handler (got {log})")
w.on_scroll = scroller("instance", True)
log.clear()
automation.scroll(1, (10, 10))
check([e[0] for e in log] == ["instance"], f"the instance's own on_scroll wins (got {log})")


class Plain(mcrfpy.Frame):
    pass


s = fresh("s730_plain")
under = mcrfpy.Frame(pos=(0, 0), size=(100, 100))
under.on_scroll = scroller("under")
s.children.append(under)
s.children.append(Plain(pos=(0, 0), size=(100, 100)))
log.clear()
automation.scroll(1, (10, 10))
check([e[0] for e in log] == ["under"], f"a handler-less subclass is transparent to the wheel (got {log})")

# --- a raising handler consumes (continue mode) -----------------------------------------------------------
s = fresh("s730_raise")
outer = mcrfpy.Frame(pos=(0, 0), size=(200, 200))
inner = mcrfpy.Frame(pos=(0, 0), size=(100, 100))
outer.children.append(inner)
s.children.append(outer)
outer.on_scroll = scroller("outer", True)


def boom(pos, delta):
    log.append(("boom",))
    raise RuntimeError("expected: issue_730 scroll test")


inner.on_scroll = boom
log.clear()
mcrfpy.config.exit_on_exception = False
real_stderr, sys.stderr = sys.stderr, io.StringIO()
try:
    automation.scroll(1, (10, 10))
finally:
    captured, sys.stderr = sys.stderr.getvalue(), real_stderr
    mcrfpy.config.exit_on_exception = True
check(log == [("boom",)], f"a raising scroll handler consumes the event (got {log})")
check(captured.count("Traceback (most recent call last)") == 1
      and captured.count("RuntimeError: expected: issue_730 scroll test") == 1,
      "continue mode: the raise was reported once, on sys.stderr (%d tracebacks)"
      % captured.count("Traceback (most recent"))

# --- per-kind opacity ---------------------------------------------------------------------------------------
s = fresh("s730_opacity")
below = mcrfpy.Frame(pos=(0, 0), size=(200, 200))
below.on_scroll = scroller("below")
below.on_click = clicker("below")
click_only = mcrfpy.Frame(pos=(0, 0), size=(200, 200))
click_only.on_click = clicker("click_only")
hover_only = mcrfpy.Frame(pos=(0, 0), size=(200, 200))
hover_only.on_enter = lambda p: log.append(("hover_only", "enter"))
for d in (below, click_only, hover_only):
    s.children.append(d)
log.clear()
automation.scroll(1, (20, 20))
check([e for e in log if e[0] == "below"] == [("below", (20, 20), (0, 1))],
      f"the wheel passes a click-only and a hover-only drawable to the scroll handler below (got {log})")
log.clear()
automation.click((20, 20))
check([e[0] for e in log] == ["click_only", "click_only"],
      f"a click still stops at the click-only drawable (got {log})")
scroll_top = mcrfpy.Frame(pos=(0, 0), size=(200, 200))
scroll_top.on_scroll = scroller("scroll_top", None)
s.children.append(scroll_top)
log.clear()
automation.scroll(1, (20, 20))
check([e[0] for e in log] == ["scroll_top"],
      f"an unconsumed wheel is dropped at the root, never given to a covered sibling (got {log})")
log.clear()
automation.click((20, 20))
check([e[0] for e in log] == ["click_only", "click_only"],
      f"a scroll-only drawable on top does not block clicks (got {log})")

# --- geometry: nested offset, rotation, scene.pos, clipping ------------------------------------------------
s = fresh("s730_geom")
parent = mcrfpy.Frame(pos=(100, 100), size=(200, 200))
child = mcrfpy.Frame(pos=(50, 50), size=(40, 40))
child.on_scroll = scroller("child", True)
parent.children.append(child)
s.children.append(parent)
log.clear()
automation.scroll(1, (160, 160))
automation.scroll(1, (145, 145))
check([e[0] for e in log] == ["child"], f"nested offsets: inside hits, outside misses (got {log})")

s = fresh("s730_rot")
rot = mcrfpy.Frame(pos=(200, 200), size=(100, 20))
rot.rotation = 90   # about pos: the 100x20 box now hangs down-left of (200, 200)
rot.on_scroll = scroller("rot", True)
s.children.append(rot)
log.clear()
automation.scroll(1, (190, 250))   # inside the rotated box
automation.scroll(1, (250, 210))   # inside the unrotated box only
check([e[0] for e in log] == ["rot"], f"a rotated drawable takes the wheel where it is drawn (got {log})")

s = fresh("s730_scenepos")
sp = mcrfpy.Frame(pos=(0, 0), size=(50, 50))
sp.on_scroll = scroller("sp", True)
s.children.append(sp)
s.pos = (300, 300)
log.clear()
automation.scroll(1, (20, 20))
automation.scroll(1, (320, 320))
check([e[0] for e in log] == ["sp"] and log[0][1] == (320, 320),
      f"scene.pos is honoured; the handler gets the game position (got {log})")
s.visible = False
log.clear()
automation.scroll(1, (320, 320))
check(log == [], f"an invisible scene takes no wheel (got {log})")

s = fresh("s730_clip")
clip = mcrfpy.Frame(pos=(0, 0), size=(100, 100), clip_children=True)
out = mcrfpy.Frame(pos=(150, 0), size=(50, 50))
out.on_scroll = scroller("out", True)
clip.children.append(out)
s.children.append(clip)
log.clear()
automation.scroll(1, (160, 10))
check(log == [], f"a child outside a clipping Frame takes no wheel (got {log})")

# --- no capture, no hover change ---------------------------------------------------------------------------
s = fresh("s730_capture")
a = mcrfpy.Frame(pos=(0, 0), size=(100, 100))
a.on_click = clicker("a")
b = mcrfpy.Frame(pos=(200, 0), size=(100, 100))
b.on_scroll = scroller("b", True)
b.on_enter = lambda p: log.append(("b", "enter"))
b.on_exit = lambda p: log.append(("b", "exit"))
s.children.append(a)
s.children.append(b)
automation.mouseDown((10, 10))
check(mcrfpy.mouse.capture is a, "a consumed press captures")
log.clear()
automation.scroll(1)
check(log == [], f"the wheel at the pointer, over the click-only holder: nobody (got {log})")
log.clear()
automation.scroll(1, (250, 50))
check([e for e in log if e[1] != "enter"] == [("b", (250, 50), (0, 1))],
      f"during a capture the wheel goes by position, not to the holder (got {log})")
check(mcrfpy.mouse.capture is a, "the wheel leaves the capture as it is")
automation.mouseUp((10, 10))
check(mcrfpy.mouse.capture is None, "released")
# ...and a scroll handler that consumes takes no capture.
automation.moveTo((250, 50))
log.clear()
automation.scroll(1)
check(log == [("b", (250, 50), (0, 1))], f"the wheel at the pointer (got {log})")
check(mcrfpy.mouse.capture is None, "a consumed wheel captures nothing")
check(b.hovered, "hover is where the pointer is")
log.clear()
automation.scroll(-1)
check(log == [("b", (250, 50), (0, -1))] and b.hovered,
      f"the wheel neither enters nor exits anything (got {log})")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
