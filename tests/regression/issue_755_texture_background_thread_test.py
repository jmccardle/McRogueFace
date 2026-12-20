"""Textures made on a background thread under mcrfpy.lock() draw as main-thread ones (#755 U1).

The render-waist plan moves texture creation behind a main-thread-only render device with
lazy upload. Today SFML hides the question: each thread that touches GL gets its own
context, sharing objects with the others. This pins the behaviour the port must keep: a
thread holding mcrfpy.lock() can load a Texture from a file, from_bytes, hsl_shift and
from_font, and build a scene with them, and that scene's screenshot is byte-identical to
the same scene built on the main thread (also after the thread has ended).
"""
import os
import sys
import tempfile
import threading
import time

import mcrfpy
from mcrfpy import automation

ASSET = "assets/kenney_tinydungeon.png"
FONT = "assets/McRogueFaceMono-Regular.ttf"


def make_textures():
    rgba = b"".join(bytes([(x * 8) % 256, (y * 8) % 256, 128, 255])
                    for y in range(32) for x in range(32))
    t = {"file": mcrfpy.Texture(ASSET, 16, 16),
         "bytes": mcrfpy.Texture.from_bytes(rgba, 32, 32, 16, 16),
         "font": mcrfpy.Font(FONT)}
    t["hsl"] = t["file"].hsl_shift(120.0, 0.0, 0.0)
    t["atlas"] = mcrfpy.Texture.from_font(t["font"], 16)
    return t


def build_scene(name, t):
    s = mcrfpy.Scene(name)
    s.children.append(mcrfpy.Sprite(pos=(10, 10), texture=t["file"], sprite_index=5, scale=4))
    s.children.append(mcrfpy.Sprite(pos=(90, 10), texture=t["bytes"], sprite_index=3, scale=4))
    s.children.append(mcrfpy.Sprite(pos=(170, 10), texture=t["hsl"], sprite_index=5, scale=4))
    s.children.append(mcrfpy.Sprite(pos=(250, 10), texture=t["atlas"], sprite_index=33, scale=4))
    s.children.append(mcrfpy.Caption(text="Hello U1", pos=(10, 120), font=t["font"]))
    return s


def shot(scene, path):
    scene.activate()
    automation.screenshot(path)
    with open(path, "rb") as f:
        return f.read()


with tempfile.TemporaryDirectory() as tmp:
    on_main = shot(build_scene("u1_main", make_textures()), os.path.join(tmp, "main.png"))
    blank = shot(mcrfpy.Scene("u1_blank"), os.path.join(tmp, "blank.png"))
    assert on_main != blank, "the main-thread scene drew nothing"

    result = {}
    ready = threading.Event()

    def worker():
        ready.set()   # about to ask for the lock
        try:
            with mcrfpy.lock():
                result["scene"] = build_scene("u1_thread", make_textures())
        except BaseException as e:  # reported below, on the main thread
            result["error"] = repr(e)

    thread = threading.Thread(target=worker)
    thread.start()
    assert ready.wait(30), "the worker thread never started"
    # step() opens the lock's window once per frame; a window that passes before the worker
    # is waiting in lock() grants nothing, so keep stepping until it is done or a wall-clock
    # deadline passes (a step count alone raced the thread's start: 2 runs in 5 failed).
    deadline = time.monotonic() + 30
    while thread.is_alive() and time.monotonic() < deadline:
        mcrfpy.step(0.016)
        time.sleep(0.001)   # hand the GIL to the worker between frames
    thread.join(5)
    assert not thread.is_alive(), "the worker never got the lock"
    assert "error" not in result, f"creating textures on the worker raised {result['error']}"
    on_thread = shot(result["scene"], os.path.join(tmp, "thread.png"))
    if on_thread != on_main:
        print("FAIL: the scene built on the worker thread draws differently")
        sys.exit(1)

print("PASS")
sys.exit(0)
