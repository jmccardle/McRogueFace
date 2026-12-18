"""Regression test for #734 - scene.on_key leaked its argument tuple and return value.

PyKeyCallable::call never released the (key, state) tuple it built, nor the
handler's return value, so every key event leaked one tuple (holding a reference
to the Key and InputState members) and, when the handler returned an object,
one reference to that object.
"""
import mcrfpy
from mcrfpy import automation
import sys

N = 50


class Token:
    pass


def main():
    scene = mcrfpy.Scene("t734")
    mcrfpy.current_scene = scene

    token = Token()
    calls = []

    def on_key(key, state):
        calls.append(1)
        return token          # a non-None return must not be kept alive by the engine

    scene.on_key = on_key

    # Warm up so any one-time caching is done before counting.
    automation.keyDown('a')
    automation.keyUp('a')
    calls.clear()

    key_before = sys.getrefcount(mcrfpy.Key.A)
    pressed_before = sys.getrefcount(mcrfpy.InputState.PRESSED)
    token_before = sys.getrefcount(token)

    for _ in range(N):
        automation.keyDown('a')
        automation.keyUp('a')

    assert len(calls) == 2 * N, f"expected {2 * N} events, got {len(calls)}"

    key_growth = sys.getrefcount(mcrfpy.Key.A) - key_before
    pressed_growth = sys.getrefcount(mcrfpy.InputState.PRESSED) - pressed_before
    token_growth = sys.getrefcount(token) - token_before

    ok = True
    for name, growth in (("Key.A", key_growth), ("InputState.PRESSED", pressed_growth),
                         ("returned object", token_growth)):
        if growth != 0:
            print(f"FAIL: {name} refcount grew by {growth} over {2 * N} key events")
            ok = False

    print("PASS" if ok else "FAIL")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
