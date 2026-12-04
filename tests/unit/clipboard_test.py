"""#592: mcrfpy.clipboard, get() -> str and set(text: str).

Headless (this test) uses an in-process store: it never touches a desktop clipboard, starts
empty, and set() then get() returns exactly the text set, UTF-8 included (#477). The same
rules hold on every backend: set() takes a str only (TypeError otherwise) and rejects a NUL
character (ValueError), which no system clipboard can carry. The windowed backend, which is
the real (X11) clipboard, is tested by tests/integration/clipboard_system_test.py.
"""
import sys

import mcrfpy

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


import mcrfpy.clipboard as cb_import
clip = mcrfpy.clipboard
check(cb_import is clip, "import mcrfpy.clipboard gives the same module")
check(clip.get() == "", f"headless starts empty, got {clip.get()!r}")

for text in ("hello", "", "line one\nline two\ttab", "héllo ✓ 日本語 \U0001F600", "x" * 100000):
    r = clip.set(text)
    check(r is None, "set() returns None")
    got = clip.get()
    check(type(got) is str and got == text, f"round trip of {text[:20]!r} (len {len(text)})")

clip.set("keep")
for bad in (None, 5, b"bytes", ["a"]):
    try:
        clip.set(bad)
        check(False, f"set({bad!r}) raises TypeError")
    except TypeError:
        check(True, f"set({bad!r}) raises TypeError")
try:
    clip.set("a\x00b")
    check(False, "set() with a NUL raises ValueError")
except ValueError:
    check(True, "set() with a NUL raises ValueError")
try:
    clip.set("\ud800")
    check(False, "set() with a lone surrogate raises UnicodeEncodeError")
except UnicodeEncodeError:
    check(True, "set() with a lone surrogate raises UnicodeEncodeError")
check(clip.get() == "keep", "a refused set() leaves the clipboard unchanged")

for args in ((), ("a", "b")):
    try:
        clip.set(*args)
        check(False, f"set{args!r} raises TypeError")
    except TypeError:
        check(True, f"set{args!r} raises TypeError")
try:
    clip.get("x")
    check(False, "get('x') raises TypeError")
except TypeError:
    check(True, "get('x') raises TypeError")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
