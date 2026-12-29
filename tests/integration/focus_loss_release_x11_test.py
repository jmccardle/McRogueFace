"""#821 (desktop): a key held when a real X window loses focus is RELEASED with
mcrfpy.window.focused False, then on_unfocus; a real release while focused sees True.

On an X FocusOut SDL releases the keys it holds (SDL_ResetKeyboard: a KEY_UP each) and only then
queues SDL_EVENT_WINDOW_FOCUS_LOST, so the platform must recognise those key-ups as the focus
loss's (Sdl3Platform.cpp, releasedByFocusLoss) for the engine to report the window unfocused
while they are delivered.

Real input (XTEST on a private Xvfb, focus moved with XSetInputFocus by xdotool), handled before
the child's first frame (_x11_input.py). SKIPs without xdotool, xwininfo or Xvfb.
"""
import _x11_input as x

x.need_tools("xwininfo")

CHILD = r'''
sc = mcrfpy.Scene("focus821"); mcrfpy.current_scene = sc
def on_key(key, action):
    log("KEY", key.name, action.name, mcrfpy.window.focused)
    if key == mcrfpy.Key.F12 and action == mcrfpy.InputState.RELEASED:
        done()
sc.on_key = on_key
mcrfpy.window.on_focus = lambda: log("FOCUS", mcrfpy.window.focused)
mcrfpy.window.on_unfocus = lambda: log("UNFOCUS", mcrfpy.window.focused)
root = subprocess.run(["xwininfo", "-root"], capture_output=True, text=True).stdout
root = root.split("Window id:")[1].split()[0]
# The pointer leaves first: focus on the root goes to the window under the pointer (X's
# NotifyPointer), which SDL ignores (platform_events_x11_test.py).
xdo("mousemove", 1250, 790)
tap("b")                    # a real keystroke while focused
xkey("a", True)             # held...
time.sleep(0.05)
xdo("windowfocus", "--sync", root)   # ...when the window loses the focus
xkey("a", False)            # its real release goes elsewhere
xdo("windowfocus", "--sync", WIN)
time.sleep(0.05)
tap("F12")
handlers_run_next()
'''

with x.Display() as d:
    rc, lines, err = d.run_child(CHILD)

check = x.Checks()
x.report_child(check, rc, lines, err)
got = x.events(lines)
# The prelude focuses the window (xdotool windowfocus): an on_focus may come first.
first_key = next((i for i, e in enumerate(got) if e[0] == "KEY"), len(got))
got = got[first_key:]
check(got == [("KEY", "B", "PRESSED", "True"), ("KEY", "B", "RELEASED", "True"),
              ("KEY", "A", "PRESSED", "True"), ("KEY", "A", "RELEASED", "False"),
              ("UNFOCUS", "False"), ("FOCUS", "True"),
              ("KEY", "F12", "PRESSED", "True"), ("KEY", "F12", "RELEASED", "True")],
      "a real release sees focused True; the focus loss's release sees False, then on_unfocus, "
      "then on_focus: %r" % (got,))
check.finish()
