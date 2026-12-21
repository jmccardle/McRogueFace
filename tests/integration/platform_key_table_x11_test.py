"""#731 B3: every mcrfpy.Key arrives from a real X keyboard as the key SFML 2.6 named it.

The key table test, on the real path: a windowed engine on a private Xvfb, keys pressed with
XTEST (xdotool without --window, so the X server makes the events). Every one of the 101 keys is
pressed and released by its X keysym, and on_key must report it as the Key whose value is its
position in mcrf::Key (SFML 2.6's order, src/EngineTypes.h MCRF_KEY_LIST), PRESSED then RELEASED.
Then the extra keysyms SFML's X11 table maps onto a key it already has: KP_Enter is ENTER and
KP_Delete is PERIOD (ISO_Level3_Shift, AltGr, is RIGHT_ALT too; Xvfb's US map has no key for
it, so it is not pressed here). Then the
numeric keypad again with NumLock on: SFML names the keypad keys by their NumLock-off keysym,
so they stay NUMPAD_n.

The SDL3 backend's table (src/backend/sdl3/Sdl3Keys.h) also proves at compile time that every
Key is listed exactly once and no SDL key code twice; this test is that the codes are the right
ones. It was written against the SFML build, which was the specification (decision Q4: keys are
the letter on the key), and passed there before B10 removed it. Runs before the child's first frame (_x11_input.py), so it needs no
drawing. SKIPs without xdotool or Xvfb.
"""
import _x11_input as x

x.need_tools("xmodmap")

# mcrf::Key order (the value is the index), with the X keysym that SFML maps to each.
KEYSYMS = (
    [chr(c) for c in range(ord("a"), ord("z") + 1)] +          # A..Z
    [str(d) for d in range(10)] +                                # NUM_0..NUM_9
    ["Escape", "Control_L", "Shift_L", "Alt_L", "Super_L", "Control_R", "Shift_R", "Alt_R",
     "Super_R", "Menu", "bracketleft", "bracketright", "semicolon", "comma", "period",
     "apostrophe", "slash", "backslash", "grave", "equal", "minus", "space", "Return",
     "BackSpace", "Tab", "Prior", "Next", "End", "Home", "Insert", "Delete", "KP_Add",
     "KP_Subtract", "KP_Multiply", "KP_Divide", "Left", "Right", "Up", "Down"] +
    # The keypad digits by their NumLock-off keysyms (the ones SFML looks up).
    ["KP_Insert", "KP_End", "KP_Down", "KP_Next", "KP_Left", "KP_Begin", "KP_Right",
     "KP_Home", "KP_Up", "KP_Prior"] +
    ["F%d" % n for n in range(1, 16)] +
    ["Pause"]
)
assert len(KEYSYMS) == 101, len(KEYSYMS)
KEY = {name: i for i, name in enumerate(KEYSYMS)}
ALIASES = [("KP_Enter", KEY["Return"]), ("KP_Delete", KEY["period"])]
NUMLOCK_DIGITS = [("KP_%d" % d, KEY["KP_Insert"] + d) for d in range(10)]

CHILD = r'''
KEYSYMS = %r
ALIASES = %r
NUMLOCK_DIGITS = %r
TOTAL = %d
seen = [0]
sc = mcrfpy.Scene("keys"); mcrfpy.current_scene = sc
def on_key(key, action):
    # Every handler runs in the first frame, after this script: count to the end marker.
    log("KEY", int(key), action.name)
    seen[0] += 1
    if seen[0] == TOTAL:
        done()
sc.on_key = on_key
press = tap   # one key at a time, by keycode (_x11_input.py)
for name in KEYSYMS:
    press(name)
for name, _ in ALIASES:
    press(name)
press("Num_Lock")
for name, _ in NUMLOCK_DIGITS:
    press(name)
press("Num_Lock")
press("Escape")   # the end marker
handlers_run_next()
'''

with x.Display() as d:
    # Xvfb's map gives keycodes 191-193 (evdev FK13-FK15, where a keyboard with F13-F15 has
    # them) to XF86 launch keysyms. Map them as such a keyboard's would be, before the child
    # starts, so both backends read the same map.
    import subprocess
    subprocess.run(["xmodmap", "-e", "keycode 191 = F13", "-e", "keycode 192 = F14",
                    "-e", "keycode 193 = F15"], env=d.env, check=True, timeout=30)
    total = 2 * (len(KEYSYMS) + len(ALIASES) + 2 + len(NUMLOCK_DIGITS) + 1)
    rc, lines, err = d.run_child(CHILD % (KEYSYMS, ALIASES, NUMLOCK_DIGITS, total))

check = x.Checks()
x.report_child(check, rc, lines, err)
got = [(int(e[1]), e[2]) for e in x.events(lines) if e[0] == "KEY"]

num_lock = -1   # mcrf::Key has no NumLock: SFML reports it as Unknown
expected = []
for i in range(101):
    expected += [(i, "PRESSED"), (i, "RELEASED")]
for _, k in ALIASES:
    expected += [(k, "PRESSED"), (k, "RELEASED")]
expected += [(num_lock, "PRESSED"), (num_lock, "RELEASED")]
for _, k in NUMLOCK_DIGITS:
    expected += [(k, "PRESSED"), (k, "RELEASED")]
expected += [(num_lock, "PRESSED"), (num_lock, "RELEASED")]
expected += [(KEY["Escape"], "PRESSED"), (KEY["Escape"], "RELEASED")]

labels = (KEYSYMS + [a for a, _ in ALIASES] + ["Num_Lock"] + [n for n, _ in NUMLOCK_DIGITS] +
          ["Num_Lock", "Escape"])
check(len(got) == len(expected), "%d key events (got %d)" % (len(expected), len(got)))
for n, want in enumerate(expected):
    have = got[n] if n < len(got) else None
    label = labels[n // 2]
    check(have == want, "%s %s -> Key value %d (got %r)" % (label, want[1], want[0], have))
check.finish()
