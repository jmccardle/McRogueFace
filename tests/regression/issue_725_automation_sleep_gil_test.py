"""#725: automation functions that sleep let other Python threads run meanwhile.

sleep_ms() held the GIL. Here the switch interval is so long that the interpreter never takes the
GIL from the main thread: another thread runs only if the main thread gives it up, which nothing
in these loops does except the sleep. So before the fix the thread cannot run however often the
call is repeated, and after it a slow machine only needs more calls.
"""
import sys
import threading

import mcrfpy
from mcrfpy import automation

mcrfpy.current_scene = mcrfpy.Scene("gil")
CALLS = {
    "moveTo(duration=)": lambda: automation.moveTo((5, 5), duration=0.01),
    "moveRel(duration=)": lambda: automation.moveRel((1, 0), duration=0.01),
    "click()": lambda: automation.click((5, 5)),
    "typewrite(interval=)": lambda: automation.typewrite("ab", interval=0.01),
    "hotkey()": lambda: automation.hotkey("ctrl", "a"),
    "dragTo(duration=)": lambda: automation.dragTo((20, 20), duration=0.04),
}
failures = []
normal = sys.getswitchinterval()
for name, call in CALLS.items():
    go, ran = threading.Event(), threading.Event()

    def worker():
        go.wait()
        ran.set()

    thread = threading.Thread(target=worker)
    thread.start()
    sys.setswitchinterval(1000)
    try:
        go.set()
        if ran.is_set():
            failures.append("%s: the thread ran before the call: the test proves nothing" % name)
        for _ in range(200):
            call()
            if ran.is_set():
                break
        else:
            failures.append("%s: no other thread ran while it slept" % name)
    finally:
        sys.setswitchinterval(normal)
    thread.join()
if failures:
    print("\n".join("FAIL: " + f for f in failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
