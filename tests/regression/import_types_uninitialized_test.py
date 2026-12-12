"""TileMapFile / TileSetFile / LdtkProject made with `Type.__new__(Type)` (__init__ never ran).

Their methods and properties dereferenced a null `data` pointer and segfaulted. Now every
one raises RuntimeError. The test walks dir(Type), so a method or property added later
without the guard (MCRF_REQUIRE_INITIALIZED) fails here. WangSet and AutoRuleSet cannot be
constructed from Python at all.
"""
import sys

import mcrfpy

failures = []


def check(cond, label):
    if cond:
        print(f"  ok: {label}")
    else:
        print(f"  FAIL: {label}")
        failures.append(label)


for T in (mcrfpy.TileMapFile, mcrfpy.TileSetFile, mcrfpy.LdtkProject):
    print(T.__name__)
    obj = T.__new__(T)
    check(isinstance(repr(obj), str), f"{T.__name__}: repr of an uninitialized object works")
    names = [n for n in dir(T) if not n.startswith("_")]
    check(len(names) >= 8, f"{T.__name__}: found {len(names)} public members")
    for name in names:
        attr = getattr(T, name)
        try:
            if callable(attr):
                getattr(obj, name)()          # no arguments: the guard comes before argument parsing
            else:
                getattr(obj, name)
        except RuntimeError as e:
            check("not initialized" in str(e), f"{T.__name__}.{name}: RuntimeError names the problem ({e})")
        except Exception as e:
            check(False, f"{T.__name__}.{name}: raised {type(e).__name__}, expected RuntimeError: {e}")
        else:
            check(False, f"{T.__name__}.{name}: returned instead of raising")

# The reported calls, with real arguments.
tm = mcrfpy.TileMapFile.__new__(mcrfpy.TileMapFile)
try:
    tm.apply_to_tile_layer(mcrfpy.TileLayer(name="g", grid_size=(2, 2)), "Ground")
    check(False, "apply_to_tile_layer on an uninitialized TileMapFile")
except RuntimeError:
    check(True, "apply_to_tile_layer on an uninitialized TileMapFile raises RuntimeError")
try:
    mcrfpy.LdtkProject.__new__(mcrfpy.LdtkProject).ruleset("x")
    check(False, "ruleset on an uninitialized LdtkProject")
except RuntimeError:
    check(True, "ruleset on an uninitialized LdtkProject raises RuntimeError")

# Types that are only ever made by their parent have no constructor.
for name in ("WangSet", "AutoRuleSet"):
    T = getattr(mcrfpy, name, None)
    if T is None:
        print(f"  {name} is not exported: nothing to construct")
        continue
    try:
        T.__new__(T)
        check(False, f"{name}.__new__ must not create an object")
    except TypeError:
        check(True, f"{name}.__new__ raises TypeError")

if failures:
    print(f"FAIL: {len(failures)} check(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
