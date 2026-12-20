"""The engine's image codec decodes and encodes as SFML 2.6 did, byte for byte (#755 S2).

mcrf::Image (src/render/Image.cpp) replaced sf::Image: it calls the stb_image /
stb_image_write copies SFML vendors, as SFML's ImageLoader calls them. The digests below
were taken from the last SFML-encoded build (9de0c636): a file decodes to the same pixels,
and a screenshot is written with the same bytes in every format sf::Image::saveToFile wrote.
The scene is one unscaled opaque sprite filling the window, so the screenshot's pixels are
the texture's bytes exactly and the digests pin the codec, not the rasteriser.
"""
import hashlib
import os
import sys
import tempfile

import mcrfpy
from mcrfpy import automation

FAILURES = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        FAILURES.append(msg)


def sha(b):
    return hashlib.sha256(b).hexdigest()


# Decode: the engine asset's pixels, as sf::Image::loadFromFile gave them.
tex = mcrfpy.Texture("assets/kenney_tinydungeon.png", 16, 16)
check(sha(tex.pixels()) == "0ec7ac1826bfbc2763570637744b6362ea2f7f080cc504c0be13d78a1ef151d3",
      "kenney_tinydungeon.png decodes to SFML's pixels")

# Encode: a window-sized opaque texture drawn 1:1.
W, H = (int(n) for n in mcrfpy.Window.get().resolution)
check((W, H) == (1024, 768), f"headless window is 1024x768 (the digests' size): {(W, H)}")
rgba = b"".join(bytes(v for x in range(W)
                      for v in ((x * 7 + y) % 256, (y * 5) % 256, (x ^ y) % 256, 255))
                for y in range(H))
scene = mcrfpy.Scene("image_codec")
scene.children.append(mcrfpy.Sprite(pos=(0, 0), texture=mcrfpy.Texture.from_bytes(rgba, W, H, W, H),
                                    sprite_index=0))
scene.activate()
check(mcrfpy.Window.get().screenshot() == rgba, "Window.screenshot() bytes are the texture's pixels")

SFML_DIGESTS = {
    "png": "9ab50c2fbc759b2d1ce0362359a86826098954e1b4aff4e097c1ac1c7a091afb",
    "bmp": "e89e5856e19fd6742a9b2293a31951df45a6838ace94c045479d5ac0852ae056",
    "tga": "41c6c31da84241eeb4c387cfb1cc3bc66b24dc83a85bdac03da5b71397bc6cfe",
    "jpg": "1d209164f21aee7061396d835eb23586e16c3cccbe256a5646af5a9e28f88286",
}
with tempfile.TemporaryDirectory() as tmp:
    for ext, digest in SFML_DIGESTS.items():
        for name in ("shot." + ext, "SHOT." + ext.upper()):   # the extension is case-insensitive
            path = os.path.join(tmp, name)
            ok = automation.screenshot(path)
            check(ok is True and os.path.exists(path), f"automation.screenshot({name!r}) wrote it")
            if os.path.exists(path):
                with open(path, "rb") as f:
                    check(sha(f.read()) == digest, f"{name} has SFML's bytes")
    path = os.path.join(tmp, "shot.jpeg")
    check(automation.screenshot(path) is True, "'.jpeg' is JPEG")

    # An unknown format: automation.screenshot() returns False (its API, validate_screenshot_test);
    # Window.screenshot() raises, naming the format.
    bad = os.path.join(tmp, "shot.webp")
    check(automation.screenshot(bad) is False and not os.path.exists(bad),
          "automation.screenshot('.webp') returns False and writes nothing")
    try:
        mcrfpy.Window.get().screenshot(bad)
        check(False, "Window.screenshot('.webp') raises")
    except IOError as e:
        check("webp" in str(e), f"Window.screenshot('.webp') raises naming the format: {e}")

# A file that does not decode: IOError with the decoder's reason after the file name.
try:
    mcrfpy.Texture("no/such/file.png", 16, 16)
    check(False, "a missing file raises")
except IOError as e:
    check("no/such/file.png (" in str(e), f"a missing file raises with a reason: {e}")

if FAILURES:
    print(f"FAIL: {len(FAILURES)} check(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
