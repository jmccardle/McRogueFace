"""A texture released on a background thread is given back on the device thread (#755 S2).

Device calls are made on the thread that created the device (src/render/Texture.h). A
Texture's device texture is made there (at once, or at its first draw when the Texture was
built under mcrfpy.lock() on another thread), and when the last reference to it goes on
another thread its device texture is queued and destroyed on the device thread at the next
frame. A debug build (make debug / asan) aborts on a device call made off the device thread,
so this test fails there if a release reaches the device from the worker.

Here a worker builds textures and sprites under the lock, the main thread draws them (their
first draw makes their device textures), a second worker drops every reference to them, and
the main thread keeps drawing, and makes and draws a new texture, with the same pixels as
before.
"""
import os
import sys
import tempfile
import threading
import time

import mcrfpy
from mcrfpy import automation

ASSET = "assets/kenney_tinydungeon.png"


def run_locked(fn):
    """fn() on a worker thread holding mcrfpy.lock(); the main thread steps until it is done."""
    box = {}

    def worker():
        try:
            with mcrfpy.lock():
                box["result"] = fn()
        except BaseException as e:  # reported on the main thread
            box["error"] = repr(e)

    t = threading.Thread(target=worker)
    t.start()
    deadline = time.monotonic() + 60
    while t.is_alive() and time.monotonic() < deadline:
        mcrfpy.step(0.016)   # step() opens the lock's window once per frame
    t.join(5)
    assert not t.is_alive(), "the worker never got the lock"
    assert "error" not in box, f"the worker raised {box['error']}"
    return box.get("result")


def shot(path):
    automation.screenshot(path)
    with open(path, "rb") as f:
        return f.read()


scene = mcrfpy.Scene("release_thread")
scene.activate()


def build():
    rgba = bytes((i * 13) % 256 for i in range(32 * 32 * 4))
    file_tex = mcrfpy.Texture(ASSET, 16, 16)
    textures = [file_tex, mcrfpy.Texture.from_bytes(rgba, 32, 32, 16, 16), file_tex.hsl_shift(90.0)]
    for i, t in enumerate(textures):
        scene.children.append(mcrfpy.Sprite(pos=(10 + 90 * i, 10), texture=t, sprite_index=1, scale=4))
    return None   # the worker keeps no reference: only the sprites hold the textures


with tempfile.TemporaryDirectory() as tmp:
    blank = shot(os.path.join(tmp, "blank.png"))
    run_locked(build)
    drawn = shot(os.path.join(tmp, "drawn.png"))   # first draw: device textures made here
    assert drawn != blank, "the sprites built on the worker drew nothing"

    def drop():
        while len(scene.children):
            scene.children.remove(scene.children[0])   # the last references go here

    run_locked(drop)
    for _ in range(3):
        mcrfpy.step(0.016)
    again = shot(os.path.join(tmp, "again.png"))   # releases collected on this thread
    assert again == blank, "the scene is not empty after the worker removed everything"

    # The device still works: a texture made now on the main thread draws as before.
    scene.children.append(mcrfpy.Sprite(pos=(10, 10), texture=mcrfpy.Texture(ASSET, 16, 16),
                                        sprite_index=1, scale=4))
    first = shot(os.path.join(tmp, "first.png"))
    assert first != blank, "a texture made after the releases drew nothing"

print("PASS")
sys.exit(0)
