"""#572: TerminalLayer key/text/mouse/paste/focus raise RuntimeError when on_output is None
(input has nowhere to go); write() keeps dropping replies silently."""
import sys
import mcrfpy

errors = []
MSG = "on_output is None"
K, S, B = mcrfpy.Key, mcrfpy.InputState, mcrfpy.MouseButton
tex = mcrfpy.Texture.from_font(mcrfpy.Font("assets/McRogueFaceMono-Regular.ttf"), 16)


def check(name, ok, detail=""):
    if not ok:
        errors.append(name)
        print(f"FAIL: {name} {detail}")


def raises_rt(name, fn):
    try:
        fn()
    except RuntimeError as e:
        check(name + " message", MSG in str(e), str(e))
        return
    except Exception as e:
        check(name, False, f"wrong exception {type(e).__name__}: {e}")
        return
    check(name, False, "did not raise")


calls = {
    "key(ENTER)": lambda t: t.key(K.ENTER),
    "key(plain letter, encodes to nothing)": lambda t: t.key(K.A, S.PRESSED, ()),
    "key(release, encodes to nothing)": lambda t: t.key(K.UP, S.RELEASED, ()),
    "text": lambda t: t.text("a"),
    "mouse(reporting off, encodes to nothing)": lambda t: t.mouse((1, 1), B.LEFT, S.PRESSED),
    "paste": lambda t: t.paste("hello"),
    "focus(reporting off, encodes to nothing)": lambda t: t.focus(True),
}

t = mcrfpy.TerminalLayer(texture=tex, grid_size=(10, 4))
for name, fn in calls.items():
    raises_rt(name + " without on_output", lambda fn=fn: fn(t))

# With a callback: works (and nothing raised)
out = []
t2 = mcrfpy.TerminalLayer(texture=tex, grid_size=(10, 4), on_output=out.append)
for name, fn in calls.items():
    try:
        fn(t2)
    except Exception as e:
        check(name + " with on_output", False, repr(e))
check("key reaches on_output", b"\r" in out, repr(out))
check("text reaches on_output", b"a" in out, repr(out))

# Setting it to None again raises again
t2.on_output = None
raises_rt("text after on_output cleared", lambda: t2.text("a"))

# write() keeps dropping replies silently (write-only display)
try:
    t.write(b"\x1b[6n")
except Exception as e:
    check("write DSR without on_output is silent", False, repr(e))

if errors:
    print(f"FAIL: {len(errors)}")
    sys.exit(1)
print("PASS")
sys.exit(0)
