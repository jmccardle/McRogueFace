"""#731 B3 (plan test T6, desktop): a key held down on a real X keyboard arrives as one PRESSED,
then REPEATED for each auto-repeat, then one RELEASED (#549); each repeat types its text again.

The X server makes the auto-repeats (Xvfb's default: 660 ms delay, 25 per second), so holding
a key for 1.2 s gives about a dozen; the test asks for at least three. The backend forwards a
repeat as KeyPressed and GameEngine marks it REPEATED from the held keys, on every backend.

Real input (XTEST on a private Xvfb), handled before the child's first frame, so no drawing is
needed (_x11_input.py). SKIPs without xdotool or Xvfb.
"""
import _x11_input as x

x.need_tools()

CHILD = r'''
sc = mcrfpy.Scene("repeat"); mcrfpy.current_scene = sc
def on_key(key, action):
    log("KEY", key.name, action.name)
    if key == mcrfpy.Key.F12 and action == mcrfpy.InputState.RELEASED:
        done()
sc.on_key = on_key
sc.on_text = lambda text: log("TEXT", text)
xdo("keydown", "--delay", "0", "x")
time.sleep(1.2)
xdo("keyup", "--delay", "0", "x")
xdo("key", "--delay", "0", "F12")
handlers_run_next()
'''

with x.Display() as d:
    rc, lines, err = d.run_child(CHILD)

check = x.Checks()
x.report_child(check, rc, lines, err)
got = x.events(lines)
keys = [e for e in got if e[0] == "KEY" and e[1] == "X"]
texts = [e for e in got if e[0] == "TEXT"]
repeats = [e for e in keys if e[2] == "REPEATED"]
check(bool(keys) and keys[0] == ("KEY", "X", "PRESSED"), "first X is PRESSED: %r" % (keys[:1],))
check(bool(keys) and keys[-1] == ("KEY", "X", "RELEASED"), "last X is RELEASED: %r" % (keys[-1:],))
check(len(repeats) >= 3 and len(keys) == len(repeats) + 2,
      "REPEATED in between, at least 3 (%d of %d X events)" % (len(repeats), len(keys)))
check(texts == [("TEXT", "x")] * (1 + len(repeats)),
      "the press and every repeat typed 'x' once (%d texts for %d repeats)"
      % (len(texts), len(repeats)))
check(got[-2:] == [("KEY", "F12", "PRESSED"), ("KEY", "F12", "RELEASED")], "F12 ends it")
check.finish()
