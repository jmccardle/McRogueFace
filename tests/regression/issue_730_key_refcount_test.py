"""Regression test for #730 (step 7): drawable key/text/focus handlers leak nothing (#734).

The #734 check for scene.on_key, repeated for the focus chain: every key event delivered to a
drawable's on_key (and every text to on_text, every focus change to on_focus/on_unfocus)
must release its argument tuple and the handler's return value, so the refcounts of the Key
and InputState members, of the returned object and of the handlers themselves do not grow.
"""
import gc
import sys
import mcrfpy
from mcrfpy import automation

N = 50


class Token:
    pass


def main():
    scene = mcrfpy.Scene("t730_refcount")
    mcrfpy.current_scene = scene
    token = Token()
    calls = []

    def on_key(key, state):
        calls.append("k")
        return None               # pass: the parent gets it too

    def parent_key(key, state):
        calls.append("p")
        return token              # truthy: consumed, and must not be kept alive

    def on_text(text):
        calls.append("t")
        return token

    def on_focus():
        calls.append("f")
        return token

    def on_unfocus():
        calls.append("u")
        return token

    parent = mcrfpy.Frame(pos=(0, 0), size=(100, 100))
    field = mcrfpy.Frame(pos=(0, 0), size=(10, 10))
    other = mcrfpy.Frame(pos=(50, 50), size=(10, 10))
    parent.children.append(field)
    parent.children.append(other)
    scene.children.append(parent)
    parent.on_key = parent_key
    field.on_key = on_key
    field.on_text = on_text
    for d in (field, other):
        d.on_focus = on_focus
        d.on_unfocus = on_unfocus
    scene.on_key = lambda key, state: None

    def cycle():
        field.focus()
        automation.keyDown('a')
        automation.typeText('a')
        automation.keyUp('a')
        other.focus()

    cycle()                       # warm up one-time caches
    gc.collect()
    calls.clear()
    watched = {
        "Key.A": mcrfpy.Key.A,
        "InputState.PRESSED": mcrfpy.InputState.PRESSED,
        "InputState.RELEASED": mcrfpy.InputState.RELEASED,
        "returned object": token,
        "on_key": on_key, "on_text": on_text, "on_focus": on_focus, "on_unfocus": on_unfocus,
        "parent on_key": parent_key,
        "field": field,
    }
    before = {name: sys.getrefcount(obj) for name, obj in watched.items()}
    for _ in range(N):
        cycle()
    gc.collect()

    expected = N * ["u", "f", "k", "p", "t", "k", "p", "u", "f"]
    ok = calls == expected
    if not ok:
        print(f"FAIL: unexpected call sequence {calls[:9]} ... ({len(calls)} calls)")
    for name, obj in watched.items():
        growth = sys.getrefcount(obj) - before[name]
        if growth != 0:
            print(f"FAIL: {name} refcount grew by {growth} over {N} cycles")
            ok = False
    # #441: each of the four handlers is reported to the cycle collector. A drawable whose
    # handler closes over the drawable itself is a cycle through the C++ object: it must be
    # collected once nothing else refers to it.
    import weakref
    for name in ("on_key", "on_text", "on_focus", "on_unfocus"):
        d = mcrfpy.Frame()
        setattr(d, name, lambda *a, d=d: d)
        ref = weakref.ref(d)
        del d
        gc.collect()
        if ref() is not None:
            print(f"FAIL: a Frame whose {name} refers to itself was not collected (#441)")
            ok = False

    print("PASS" if ok else "FAIL")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
