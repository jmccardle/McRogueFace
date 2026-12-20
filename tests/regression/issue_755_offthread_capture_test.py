"""Off-thread rendering goes to the device thread (#755 S5).

Rendering (screenshots, Sprite(snapshot=), a scene transition's snapshots) happens on the
render device's thread, the main thread. A thread holding mcrfpy.lock() may still ask for one:
the main thread, parked in the lock's window, draws it while the holder waits, so the result
is the same as on the main thread. A thread that does not hold the lock gets a RuntimeError
that says so (it would otherwise race the frame), and automation.screenshot() keeps returning
False for a file it cannot save.
"""
import os
import sys
import tempfile
import threading
import time

import mcrfpy
from mcrfpy import automation

scene = mcrfpy.Scene("s5_capture")
scene.children.append(mcrfpy.Frame(pos=(20, 20), size=(120, 80), fill_color=(200, 60, 30)))
scene.children.append(mcrfpy.Caption(text="off-thread", pos=(30, 120)))
scene.activate()
other = mcrfpy.Scene("s5_other")
other.children.append(mcrfpy.Frame(pos=(200, 40), size=(60, 60), fill_color=(30, 200, 60)))

with tempfile.TemporaryDirectory() as tmp:
    def read(p):
        with open(p, "rb") as f:
            return f.read()

    main_path = os.path.join(tmp, "main.png")
    assert automation.screenshot(main_path) is True
    on_main = read(main_path)
    main_pixels = mcrfpy.Window.get().screenshot()
    snap_main = mcrfpy.Sprite(snapshot=scene.children[0])

    result = {}

    def holder():
        try:
            with mcrfpy.lock():
                p = os.path.join(tmp, "thread.png")
                result["saved"] = automation.screenshot(p)
                result["path"] = p
                result["pixels"] = mcrfpy.Window.get().screenshot()
                result["snap"] = mcrfpy.Sprite(snapshot=scene.children[0])
                result["bad_save"] = automation.screenshot(os.path.join(tmp, "no", "such", "dir.png"))
        except BaseException as e:  # reported on the main thread
            result["error"] = repr(e)

    def stranger():
        try:
            mcrfpy.Window.get().screenshot()
            result["stranger"] = "no error"
        except RuntimeError as e:
            result["stranger"] = str(e)

    t = threading.Thread(target=holder)
    t.start()
    deadline = time.monotonic() + 30
    while t.is_alive() and time.monotonic() < deadline:
        mcrfpy.step(0.016)
        time.sleep(0.001)
    t.join(5)
    assert not t.is_alive(), "the lock holder never finished"
    assert "error" not in result, f"the lock holder raised {result['error']}"
    assert result["saved"] is True
    assert read(result["path"]) == on_main, "a lock holder's screenshot differs from the main thread's"
    assert result["pixels"] == main_pixels
    assert result["bad_save"] is False, "a failed save must still return False"
    snap_t = result["snap"]
    assert snap_t.texture.pixels() == snap_main.texture.pixels(), "a lock holder's snapshot differs"

    s = threading.Thread(target=stranger)
    s.start()
    s.join(30)
    assert "mcrfpy.lock()" in result.get("stranger", ""), f"unlocked thread: {result.get('stranger')!r}"

    # A lock holder's scene transition: its snapshots are drawn on the main thread too.
    def transition():
        try:
            with mcrfpy.lock():
                other.activate(mcrfpy.Transition.FADE, 0.5)
        except BaseException as e:
            result["transition_error"] = repr(e)

    t = threading.Thread(target=transition)
    t.start()
    deadline = time.monotonic() + 30
    while t.is_alive() and time.monotonic() < deadline:
        mcrfpy.step(0.016)
        time.sleep(0.001)
    t.join(5)
    assert "transition_error" not in result, result["transition_error"]
    for _ in range(60):
        mcrfpy.step(0.016)
    assert mcrfpy.current_scene is other, "the transition did not complete"

print("PASS")
sys.exit(0)
