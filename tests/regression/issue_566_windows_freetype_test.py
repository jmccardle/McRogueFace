"""#566: the Windows build rasterises text exactly as the Linux build does.

The MinGW build used to link SFML's extlibs/ FreeType 2.5.5 (2014) while Linux links the
system FreeType (2.13.3 on Debian 13), and the two hint the same glyph to different bitmaps:
DejaVu Sans Mono Bold 'A' at 16 px fit a 9 px cell on Windows and needed 10 on Linux.
tools/build_deps_windows.sh now builds modules/freetype (2.14.3; Debian 13 ships 2.13.3)
and links it into both sfml-graphics-2.dll and the engine.

This file is its own probe. Run by the suite (Linux engine) it renders the probe scene in
process, then runs itself through `wine build-windows/mcrogueface.exe` and requires the
Windows result to be identical:
  - the engine's own FreeType copy (Texture.from_font, Font.metrics): line metrics, the
    narrowest bold-'A' cell that does not clip, and the pixels of an atlas drawn through a
    TileLayer;
  - SFML's FreeType copy, inside sfml-graphics-2.dll: the pixels of Captions.
Pixels are compared as a digest of the screenshot crop, plus the count of differing pixels
when they disagree. Against FreeType 2.5.5 (the engine relinked with SFML's extlibs copy and
the old sfml-graphics-2.dll) this fails: Font.metrics(13) of the bold face is (12, 3, 15)
instead of (13, 4, 15), and 1642 atlas and 3544 caption pixels of 46080 differ.

Inputs outside git (EXTERNAL_INPUTS in run_tests.py): build-windows/mcrogueface.exe (`make
windows`) and wine. The runner reports SKIP where the build is absent.
"""
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import zlib

import mcrfpy
from mcrfpy import automation

HERE = os.path.dirname(os.path.abspath(__file__))
FONTS = os.path.join(HERE, "..", "assets", "fonts")
MARKER = "ISSUE566_PROBE "
CROP_W, CROP_H = 480, 96


def read_png_crop(path, cw, ch):
    """The top-left cw x ch pixels of an 8-bit RGB/RGBA PNG, as bytes (RGB only)."""
    d = open(path, "rb").read()
    p, idat = 8, b""
    while p < len(d):
        n, = struct.unpack(">I", d[p:p + 4])
        typ, body = d[p + 4:p + 8], d[p + 8:p + 8 + n]
        p += 12 + n
        if typ == b"IHDR":
            w, h, bd, ct = struct.unpack(">IIBB", body[:10])
            if bd != 8 or ct not in (2, 6):
                raise RuntimeError("unexpected PNG format: depth %d colour type %d" % (bd, ct))
        elif typ == b"IDAT":
            idat += body
    if w < cw or h < ch:
        raise RuntimeError("screenshot %dx%d is smaller than the %dx%d crop" % (w, h, cw, ch))
    bpp = {2: 3, 6: 4}[ct]
    raw, full, q = zlib.decompress(idat), w * bpp, 0
    stride = cw * bpp
    out, prev = bytearray(), bytearray(stride)
    for _ in range(ch):
        ft, line = raw[q], bytearray(raw[q + 1:q + 1 + stride])
        q += 1 + full
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if ft == 1: line[i] = (line[i] + a) & 255
            elif ft == 2: line[i] = (line[i] + b) & 255
            elif ft == 3: line[i] = (line[i] + ((a + b) >> 1)) & 255
            elif ft == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else (b if pb <= pc else c))) & 255
        prev = line
        for x in range(cw):
            out += line[x * bpp:x * bpp + 3]
    return bytes(out)


def shoot(scene, name):
    mcrfpy.current_scene = scene
    mcrfpy.step(0.1)
    path = "issue566_%s_%s.png" % (name, sys.platform)
    automation.screenshot(path)
    try:
        return read_png_crop(path, CROP_W, CROP_H)
    finally:
        os.remove(path)


def probe():
    """Everything FreeType decides, as a JSON-able dict, plus the raw pixel crops."""
    regular = mcrfpy.Font(os.path.join(FONTS, "DejaVuSansMono.ttf"))
    bold = mcrfpy.Font(os.path.join(FONTS, "DejaVuSansMono-Bold.ttf"))
    res = {}

    # --- the engine's FreeType (from_font, Font.metrics) ---------------------------------
    res["metrics_regular_16"] = list(regular.metrics(16))
    res["metrics_bold_13"] = list(bold.metrics(13))
    fit = None
    for w in range(6, 16):
        if mcrfpy.Texture.from_font(bold, 16, codepoints="A", cell=(w, 24)).clipped == []:
            fit = w
            break
    res["bold_A_16_narrowest_cell"] = fit
    text = "AWgjQ@%&#{}|~$"
    tex = mcrfpy.Texture.from_font(regular, 16, codepoints=text, bold=bold)
    res["atlas"] = [tex.sprite_width, tex.sprite_height, tex.ascent, tex.underline_position,
                    tex.underline_thickness, tex.clipped, tex.variant_clipped]
    cw, ch = tex.sprite_width, tex.sprite_height
    cols = len(text)
    s = mcrfpy.Scene("issue566_atlas")
    bg = mcrfpy.ColorLayer(z_index=-2, name="bg")
    tl = mcrfpy.TileLayer(z_index=-1, name="t", texture=tex)
    g = mcrfpy.Grid(grid_size=(cols, 2), pos=(0, 0), size=(cols * cw, 2 * ch),
                    center_x=cols * cw / 2, center_y=ch, texture=tex, layers=[bg, tl])
    bg.fill(mcrfpy.Color(0, 0, 255))
    tl.fill(-1)
    for i, c in enumerate(text):
        tl.set((i, 0), tex.index(c))
        tl.set((i, 1), tex.index(c, bold=True))
    s.children.append(g)
    atlas_px = shoot(s, "atlas")

    # --- SFML's FreeType (sfml-graphics) -------------------------------------------------
    s2 = mcrfpy.Scene("issue566_caption")
    s2.children.append(mcrfpy.Frame(pos=(0, 0), size=(CROP_W, CROP_H), fill_color=(0, 0, 0)))
    for i, (font, size) in enumerate(((regular, 16), (bold, 16), (regular, 11), (bold, 23))):
        s2.children.append(mcrfpy.Caption(text="AWgjQ@%& Hamburgefonstiv 0123", font=font,
                                          font_size=size, pos=(2, 2 + 22 * i),
                                          fill_color=(255, 255, 255)))
    caption_px = shoot(s2, "caption")

    res["atlas_px_sha256"] = hashlib.sha256(atlas_px).hexdigest()
    res["caption_px_sha256"] = hashlib.sha256(caption_px).hexdigest()
    return res, atlas_px, caption_px


def windows_main():
    res, atlas_px, caption_px = probe()
    out = os.environ.get("ISSUE566_OUT")
    if out:  # raw crops for the Linux side to diff when the digests disagree
        with open(out, "wb") as f:
            f.write(atlas_px + caption_px)
    print(MARKER + json.dumps(res))
    sys.exit(0)


def fail(msg):
    print("FAIL: " + msg)
    sys.exit(1)


def count_diff(a, b):
    return sum(1 for i in range(0, min(len(a), len(b)), 3) if a[i:i + 3] != b[i:i + 3])


def linux_main():
    root = os.path.normpath(os.path.join(HERE, "..", ".."))
    exe_dir = os.path.join(root, "build-windows")
    if not os.path.isfile(os.path.join(exe_dir, "mcrogueface.exe")):
        fail("build-windows/mcrogueface.exe not found; run `make windows` from the project root")
    if shutil.which("wine") is None:
        fail("wine not found; it runs the Windows build")

    lin, lin_atlas, lin_caption = probe()
    print("linux:  ", json.dumps(lin))

    raw_out = os.path.join(os.getcwd(), "issue566_windows_crops.bin")
    env = os.environ.copy()
    for var in ("PYTHONPATH", "PYTHONHOME", "PYTHONSTARTUP"):
        env.pop(var, None)
    env.update(WINEDEBUG="-all", ALSOFT_DRIVERS="null", SDL_AUDIO_DRIVER="dummy", ISSUE566_OUT=raw_out)
    try:
        r = subprocess.run(["wine", "mcrogueface.exe", "--headless", "--exec", os.path.abspath(__file__)],
                           cwd=exe_dir, env=env, capture_output=True, text=True, timeout=150)
        lines = [l for l in r.stdout.splitlines() if l.startswith(MARKER)]
        if r.returncode != 0 or len(lines) != 1:
            print(r.stdout[-3000:])
            print(r.stderr[-3000:])
            fail("the Windows probe did not complete (returncode %d)" % r.returncode)
        win = json.loads(lines[0][len(MARKER):])
        print("windows:", json.dumps(win))
        raw = open(raw_out, "rb").read()
    finally:
        if os.path.exists(raw_out):
            os.remove(raw_out)

    errors = []
    for key in lin:
        if lin[key] != win.get(key):
            errors.append("%s: linux %r, windows %r" % (key, lin[key], win.get(key)))
    if lin["atlas_px_sha256"] != win["atlas_px_sha256"]:
        errors.append("atlas pixels differ: %d of %d" % (count_diff(lin_atlas, raw[:len(lin_atlas)]),
                                                         CROP_W * CROP_H))
    if lin["caption_px_sha256"] != win["caption_px_sha256"]:
        errors.append("caption pixels differ: %d of %d" % (count_diff(lin_caption, raw[len(lin_atlas):]),
                                                           CROP_W * CROP_H))
    # Non-vacuity: the crops must actually contain text.
    if len(set(lin_caption)) < 8 or len(set(lin_atlas)) < 8:
        errors.append("the probe crops are (nearly) uniform; the scene drew no text")
    if errors:
        for e in errors:
            print("FAIL: " + e)
        sys.exit(1)
    print("PASS")
    sys.exit(0)


if sys.platform == "win32":
    windows_main()
else:
    linux_main()
