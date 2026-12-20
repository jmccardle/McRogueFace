"""#731 B3: real mouse, wheel, resize and focus events through the platform layer.

A windowed engine on a private Xvfb, driven with XTEST (xdotool). Checked, as a game sees them:
  * the pointer: on_move at the position moved to (window pixels = game coordinates here);
  * buttons LEFT, MIDDLE, RIGHT, X1, X2 (X buttons 1, 2, 3, 8, 9): on_click PRESSED / RELEASED
    at the pointer;
  * mcrfpy.mouse.left / right / middle are the buttons' real-time state (asked while held);
  * the wheel (X buttons 4-7): on_scroll with +1 up, -1 down, -1 left, +1 right (#548);
  * a resize by the window system: Scene.on_resize with the new size;
  * focus moved away and back: window.on_unfocus, then window.on_focus (#591).

Handled before the child's first frame, so no drawing is needed (_x11_input.py). SKIPs without
xdotool or Xvfb.
"""
import _x11_input as x

x.need_tools("xwininfo")

CHILD = r'''
class S(mcrfpy.Scene):
    def on_resize(self, size):
        log("RESIZE", int(size[0]), int(size[1]))
sc = S("events"); mcrfpy.current_scene = sc
pad = mcrfpy.Frame(pos=(0, 0), size=(1024, 768))
def on_click(pos, button, action):
    log("CLICK", button.name, action.name, int(pos.x), int(pos.y))
    return True
def on_scroll(pos, delta):
    log("SCROLL", "%+g" % delta.x, "%+g" % delta.y, int(pos.x), int(pos.y))
    return True
def on_move(pos):
    log("MOVE", int(pos.x), int(pos.y))
pad.on_click = on_click
pad.on_scroll = on_scroll
pad.on_move = on_move    # every handler is called in the first frame, after this script
sc.children.append(pad)
def on_key(key, action):
    if action == mcrfpy.InputState.RELEASED:
        log("KEY", key.name)
    if key == mcrfpy.Key.F12 and action == mcrfpy.InputState.RELEASED:
        done()
sc.on_key = on_key
mcrfpy.window.on_focus = lambda: log("FOCUS")
mcrfpy.window.on_unfocus = lambda: log("UNFOCUS")

xdo("mousemove", "--window", WIN, 300, 200)
xdo("mousemove", "--window", WIN, 310, 205)
for b in (1, 2, 3, 8, 9):
    xdo("mousedown", b)
    if b in (1, 2, 3):
        m = mcrfpy.mouse
        print("HELD %d %d%d%d" % (b, m.left, m.middle, m.right), flush=True)
    xdo("mouseup", b)
m = mcrfpy.mouse
print("HELD 0 %d%d%d" % (m.left, m.middle, m.right), flush=True)
for b in (4, 5, 6, 7):
    xdo("click", b)
xdo("windowsize", WIN, 800, 600)
root = subprocess.run(["xwininfo", "-root"], capture_output=True, text=True).stdout
root = root.split("Window id:")[1].split()[0]
# The pointer leaves first: focus on the root goes to the window under the pointer (X's
# NotifyPointer), which SFML reports as a focus gain and SDL ignores.
xdo("mousemove", 1250, 790)
tap("F1")     # markers: what lies between them is the focus change's alone
xdo("windowfocus", "--sync", root)
xdo("windowfocus", "--sync", WIN)
tap("F2")
tap("F12")
handlers_run_next()
'''

with x.Display() as d:
    rc, lines, err = d.run_child(CHILD)

check = x.Checks()
x.report_child(check, rc, lines, err)
got = x.events(lines)

held = [l.split()[1:] for l in lines if l.startswith("HELD ")]
check(held == [["1", "100"], ["2", "010"], ["3", "001"], ["0", "000"]],
      "mouse.left/middle/right read the held button, and nothing once released: %r" % (held,))

moves = [e for e in got if e[0] == "MOVE"]
check(("MOVE", "310", "205") in moves, "on_move at (310, 205): %r" % (moves,))
clicks = [e for e in got if e[0] == "CLICK"]
want_clicks = []
for name in ("LEFT", "MIDDLE", "RIGHT", "X1", "X2"):
    want_clicks += [("CLICK", name, "PRESSED", "310", "205"), ("CLICK", name, "RELEASED", "310", "205")]
check(clicks == want_clicks, "on_click for each button, at the pointer: %r" % (clicks,))
scrolls = [e for e in got if e[0] == "SCROLL"]
check(scrolls == [("SCROLL", "+0", "+1", "310", "205"), ("SCROLL", "+0", "-1", "310", "205"),
                  ("SCROLL", "-1", "+0", "310", "205"), ("SCROLL", "+1", "+0", "310", "205")],
      "on_scroll: up +y, down -y, left -x, right +x: %r" % (scrolls,))
resizes = [e for e in got if e[0] == "RESIZE"]
check(resizes[-1:] == [("RESIZE", "800", "600")], "on_resize (800, 600): %r" % (resizes,))
names = [e[0] if e[0] != "KEY" else e[1] for e in got if e[0] in ("FOCUS", "UNFOCUS", "KEY")]
between = names[names.index("F1") + 1:names.index("F2")] if "F1" in names and "F2" in names else None
check(between == ["UNFOCUS", "FOCUS"], "on_unfocus then on_focus: %r" % (between,))
check.finish()
