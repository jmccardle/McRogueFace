"""#600: the engine font covers code page 437, and Texture.cp437() is its preset.

The old bundled font (JetBrains Mono) lacked 42 CP437 characters (the smileys, card suits,
music notes, triangles, house, some Greek) and clipped U+2194. The engine font is now
McRogueFace Mono, a renamed subset of JuliaMono built by tools/build_font.py.

Checks:
- the font and its OFL text are next to the engine, and the old font is gone from assets/;
- the name table says McRogueFace Mono, never the reserved name JuliaMono (except in the
  upstream copyright notice, name ID 0, which is kept as it is);
- mcrfpy.default_font is that font;
- Texture.cp437() is 256 distinct characters in byte order (0x00-0xFF), and an atlas of it
  from the engine font has every one as a glyph of its own: none missing, none clipped.
"""
import os
import struct
import sys

import mcrfpy

ENGINE_DIR = os.path.dirname(os.path.realpath(sys.executable))
FONT = os.path.join(ENGINE_DIR, "assets", "McRogueFaceMono-Regular.ttf")
OFL = os.path.join(ENGINE_DIR, "assets", "McRogueFaceMono-OFL.txt")
REPO_ASSETS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "assets")

failures = []


def check(label, ok, detail=""):
    if not ok:
        failures.append(label + (": " + str(detail) if detail else ""))


def name_records(path):
    """{(nameID, platformID): text} from a TrueType file's name table (platforms 1 and 3)."""
    data = open(path, "rb").read()
    num_tables = struct.unpack(">H", data[4:6])[0]
    for i in range(num_tables):
        tag, _, offset, _ = struct.unpack(">4sIII", data[12 + 16 * i: 28 + 16 * i])
        if tag == b"name":
            break
    else:
        raise ValueError("no name table")
    _, count, storage = struct.unpack(">HHH", data[offset: offset + 6])
    out = {}
    for i in range(count):
        plat, enc, lang, nid, length, off = struct.unpack(
            ">HHHHHH", data[offset + 6 + 12 * i: offset + 18 + 12 * i])
        raw = data[offset + storage + off: offset + storage + off + length]
        if plat == 3:
            out[(nid, plat)] = raw.decode("utf-16-be")
        elif plat == 1:
            out[(nid, plat)] = raw.decode("mac-roman")
    return out


# The files.
check("engine font next to the engine", os.path.isfile(FONT), FONT)
check("OFL text next to the engine font", os.path.isfile(OFL), OFL)
if os.path.isfile(OFL):
    check("OFL text is the Open Font License", "SIL OPEN FONT LICENSE" in open(OFL).read().upper())
check("old font removed from assets/",
      not os.path.exists(os.path.join(REPO_ASSETS, "JetbrainsMono.ttf")))

# The name table.
if os.path.isfile(FONT):
    names = name_records(FONT)
    win = {nid: text for (nid, plat), text in names.items() if plat == 3}
    for nid, want in ((1, "McRogueFace Mono"), (4, "McRogueFace Mono Regular"),
                      (6, "McRogueFaceMono-Regular"), (16, "McRogueFace Mono")):
        check("name ID %d" % nid, win.get(nid) == want, win.get(nid))
    check("copyright notice kept (name ID 0)", "Copyright" in win.get(0, ""), win.get(0))
    for (nid, plat), text in names.items():
        if nid != 0:
            check("name ID %d (platform %d) does not say JuliaMono" % (nid, plat),
                  "JuliaMono" not in text, text)

# The engine's default font is it.
font = mcrfpy.default_font
check("default_font is the engine font", os.path.realpath(font.source) == os.path.realpath(FONT),
      font.source)
check("default_font family", font.family == "McRogueFace Mono", font.family)

# The CP437 preset.
cp = mcrfpy.Texture.cp437()
check("cp437() is a str", isinstance(cp, str), type(cp))
check("cp437() has 256 characters", len(cp) == 256, len(cp))
check("cp437() characters are distinct", len(set(cp)) == 256, len(set(cp)))
check("cp437() 0x20-0x7E is ASCII", cp[0x20:0x7F] == bytes(range(0x20, 0x7F)).decode("ascii"))
check("cp437() 0x80-0xFF matches Python's cp437 codec",
      cp[0x80:] == bytes(range(0x80, 0x100)).decode("cp437"))
check("cp437() 0x01-0x1F are the PC glyphs",
      cp[1:0x20] == "☺☻♥♦♣♠•◘○◙♂♀♪♫☼►◄↕‼¶§▬↨↑↓→←∟↔▲▼", cp[1:0x20])
check("cp437() 0x7F is the house", cp[0x7F] == "⌂", cp[0x7F])
check("cp437() 0x00 is a blank (figure space)", cp[0] == " ", hex(ord(cp[0])))

for size in (8, 12, 16, 24, 32):
    atlas = mcrfpy.Texture.from_font(font, size, codepoints=cp)
    check("size %d: nothing missing" % size, atlas.missing == [],
          [hex(c) for c in atlas.missing])
    check("size %d: nothing clipped" % size, atlas.clipped == [],
          [hex(c) for c in atlas.clipped])
    tiles = [atlas.index(c) for c in cp]
    check("size %d: every character has a tile" % size, 0 not in tiles,
          [hex(ord(c)) for c, t in zip(cp, tiles) if t == 0])
    check("size %d: 256 distinct tiles" % size, len(set(tiles)) == 256, len(set(tiles)))

for f in failures:
    print("FAIL: " + f)
if failures:
    sys.exit(1)
print("PASS")
sys.exit(0)
