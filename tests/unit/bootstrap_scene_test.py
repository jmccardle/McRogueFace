"""Before Python activates a scene, the engine's bootstrap scene draws a cleared frame (#755).

It replaced UITestScene, which drew demo frames, a sprite, a grid and a hint into any
frame or screenshot taken before the first scene. The bootstrap scene has no Python
wrapper, so current_scene is None while it is current.
"""
import os
import struct
import sys
import tempfile
import zlib

import mcrfpy
from mcrfpy import automation


def png_pixels(path):
    """(width, height, rows of RGBA bytes) of an 8-bit RGB/RGBA PNG."""
    data = open(path, "rb").read()
    pos, idat, w, h, ctype = 8, b"", 0, 0, 0
    while pos < len(data):
        n, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        if kind == b"IHDR":
            w, h, depth, ctype = struct.unpack(">IIBB", body[:10])
            assert depth == 8 and ctype in (2, 6), (depth, ctype)
        elif kind == b"IDAT":
            idat += body
        pos += 12 + n
    bpp = 4 if ctype == 6 else 3
    raw, stride, prev, rows = zlib.decompress(idat), w * bpp, bytearray(w * bpp), []
    for y in range(h):
        f, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b, c = prev[i], prev[i - bpp] if i >= bpp else 0
            if f == 1: line[i] = (line[i] + a) & 255
            elif f == 2: line[i] = (line[i] + b) & 255
            elif f == 3: line[i] = (line[i] + (a + b) // 2) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(bytes(line) if bpp == 4 else
                    b"".join(bytes(line[i:i + 3]) + b"\xff" for i in range(0, stride, 3)))
        prev = line
    return w, h, rows


assert mcrfpy.current_scene is None, f"no scene activated yet, got {mcrfpy.current_scene!r}"

with tempfile.TemporaryDirectory() as tmp:
    path = os.path.join(tmp, "bootstrap.png")
    automation.screenshot(path)
    w, h, rows = png_pixels(path)
    black = b"\x00\x00\x00\xff" * w
    bad = [y for y, row in enumerate(rows) if row != black]
    if bad:
        y = bad[0]
        x = next(i // 4 for i in range(0, w * 4, 4) if rows[y][i:i + 4] != b"\x00\x00\x00\xff")
        print(f"FAIL: bootstrap frame is not cleared black: {len(bad)} of {h} rows differ, "
              f"first at ({x}, {y}) = {tuple(rows[y][x * 4:x * 4 + 4])}")
        sys.exit(1)

# The first activation leaves the bootstrap scene at once, even with a transition (#379).
scene = mcrfpy.Scene("bootstrap_scene_test")
scene.activate(transition=mcrfpy.Transition.FADE, duration=1.0)
assert mcrfpy.current_scene is scene, mcrfpy.current_scene

print("PASS")
sys.exit(0)
