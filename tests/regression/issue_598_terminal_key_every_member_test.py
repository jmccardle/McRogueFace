"""#598 TerminalLayer.key() encodes every Key member (or sends nothing for it): the old
"key has no terminal encoding" ValueError was unreachable, and is gone from the docstring.
The only ValueError left is an unknown modifier name."""
import sys

import mcrfpy

errors = []


def test(name, cond, msg=""):
    if cond:
        print(f"  PASS: {name}")
    else:
        errors.append(name)
        print(f"  FAIL: {name} {msg}")


out = []
t = mcrfpy.TerminalLayer(grid_size=(20, 4), on_output=out.append)
members = [k for k in mcrfpy.Key]
bad = []
for k in members:
    for st in (mcrfpy.InputState.PRESSED, mcrfpy.InputState.REPEATED, mcrfpy.InputState.RELEASED):
        for mods in ("", "ctrl", "alt", "shift"):
            try:
                t.key(k, st, mods=mods)
            except Exception as e:
                bad.append((k.name, st.name, mods, f"{type(e).__name__}: {e}"))
test(f"every Key member ({len(members)}) is accepted", not bad, repr(bad[:5]))

# The int form reaches the same table.
bad = []
for v in range(-1, max(int(k) for k in members) + 1):
    try:
        t.key(v, mods="")
    except Exception as e:
        bad.append((v, f"{type(e).__name__}: {e}"))
test("every Key int value is accepted", not bad, repr(bad[:5]))

try:
    t.key(mcrfpy.Key.A, mods="hyper")
    test("unknown modifier raises", False)
except ValueError:
    test("unknown modifier raises ValueError", True)

doc = t.key.__doc__
test("docstring: no 'no terminal encoding'", "no terminal encoding" not in doc, doc)
test("docstring: ValueError is the modifier", "A modifier name is unknown" in doc, doc)

if errors:
    print(f"FAIL: {len(errors)} failed: {errors}")
    sys.exit(1)
print("PASS")
sys.exit(0)
