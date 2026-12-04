#!/usr/bin/env python3
"""Build the engine font, assets/McRogueFaceMono-Regular.ttf, from JuliaMono (#600).

McRogueFace Mono is a renamed subset of JuliaMono Regular (https://github.com/cormullion/juliamono),
by cormullion, under the SIL Open Font License 1.1. "JuliaMono" is a Reserved Font Name, so a
modified copy must not be called that: this script rewrites the font's names to McRogueFace Mono
(PostScript name McRogueFaceMono-Regular). The copyright notice (name ID 0) and the licence
(name IDs 13 and 14) are kept unchanged, and the OFL text ships next to the font as
assets/McRogueFaceMono-OFL.txt.

What it does, in order; any failed step exits non-zero and writes nothing:
  1. downloads the pinned JuliaMono release archive and checks its sha256 against SHA256 below;
  2. subsets JuliaMono-Regular.ttf to UNICODE_RANGES with fontTools, with no OpenType layout
     features (no ligatures or contextual alternates: a terminal cell is one character);
  3. rewrites name IDs 1, 3, 4, 6, 16 and 17;
  4. checks that every code page 437 character (CP437_GLYPHS) is in the cmap, and that no name
     record but the copyright notice (ID 0) contains "JuliaMono";
  5. writes the font and the OFL text into the output directory (default: assets/).

The output is deterministic (the head table keeps the upstream timestamp), so rerunning it on the
same pin reproduces the committed file byte for byte.

Requirements: Python 3.9+ and fontTools (pip install fonttools). fontTools is a maintainer-tool
dependency only: the engine and its tests never import it, and nothing in the build runs this.

Usage:
    python3 tools/build_font.py [--out DIR]

To move to a newer JuliaMono, change VERSION and SHA256 together, rerun, and check the
TerminalLayer / Caption tests that measure the font.
"""
import argparse
import hashlib
import io
import sys
import tarfile
import tempfile
import urllib.request
from pathlib import Path

try:
    from fontTools import subset
    from fontTools.ttLib import TTFont
except ImportError:
    sys.exit("build_font.py needs fontTools: pip install fonttools")

VERSION = "v0.63.2"
URL = f"https://github.com/cormullion/juliamono/releases/download/{VERSION}/JuliaMono-ttf.tar.gz"
SHA256 = "be6517295198ec5c92bdbaad42f4f6f8d83f921d80512b79f54fe036add95c0c"
SOURCE_MEMBER = "JuliaMono-Regular.ttf"
LICENSE_MEMBER = "LICENSE"

FONT_NAME = "McRogueFaceMono-Regular.ttf"
OFL_NAME = "McRogueFaceMono-OFL.txt"
FAMILY = "McRogueFace Mono"
POSTSCRIPT = "McRogueFaceMono-Regular"
RESERVED = "JuliaMono"

# What the engine draws: text, box drawing and the roguelike symbol blocks. Inclusive ranges.
UNICODE_RANGES = [
    (0x0020, 0x007E),    # Basic Latin
    (0x00A0, 0x024F),    # Latin-1 Supplement, Latin Extended-A and -B
    (0x02B0, 0x02FF),    # Spacing Modifier Letters
    (0x0370, 0x03FF),    # Greek and Coptic
    (0x0400, 0x04FF),    # Cyrillic
    (0x1E00, 0x1EFF),    # Latin Extended Additional
    (0x2000, 0x206F),    # General Punctuation
    (0x2070, 0x209F),    # Superscripts and Subscripts
    (0x20A0, 0x20CF),    # Currency Symbols
    (0x2100, 0x214F),    # Letterlike Symbols
    (0x2190, 0x21FF),    # Arrows
    (0x2200, 0x22FF),    # Mathematical Operators
    (0x2300, 0x23FF),    # Miscellaneous Technical
    (0x2400, 0x243F),    # Control Pictures
    (0x2500, 0x257F),    # Box Drawing
    (0x2580, 0x259F),    # Block Elements
    (0x25A0, 0x25FF),    # Geometric Shapes
    (0x2600, 0x26FF),    # Miscellaneous Symbols
    (0x2700, 0x27BF),    # Dingbats
    (0x2800, 0x28FF),    # Braille Patterns
    (0xE0A0, 0xE0B3),    # Powerline symbols (private use; the old engine font had them)
    (0x1FB00, 0x1FBFF),  # Symbols for Legacy Computing (sextants, wedges)
    (0xFFFD, 0xFFFD),    # Replacement character
]

# Code page 437 by byte value: the glyphs a PC drew for bytes 0x00-0xFF. Byte 0x00 is a blank
# cell, drawn as U+2007 FIGURE SPACE (U+0000 is not a character a font has, and U+0020 and
# U+00A0 are bytes 0x20 and 0xFF). Must match Texture.cp437() (src/PyTexture.cpp).
CP437_GLYPHS = (
    " ☺☻♥♦♣♠•◘○◙♂♀♪♫☼►◄↕‼¶§▬↨↑↓→←∟↔▲▼"
    + bytes(range(0x20, 0x7F)).decode("ascii")
    + "⌂"
    + bytes(range(0x80, 0x100)).decode("cp437")
)
assert len(CP437_GLYPHS) == 256 and len(set(CP437_GLYPHS)) == 256


def fail(msg):
    sys.exit(f"build_font.py: {msg}")


def download():
    with urllib.request.urlopen(URL, timeout=120) as resp:
        data = resp.read()
    digest = hashlib.sha256(data).hexdigest()
    if digest != SHA256:
        fail(f"{URL}: sha256 {digest}, expected {SHA256}")
    font_bytes = license_text = None
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as tar:
        for member in tar.getmembers():
            if not member.isfile():
                continue
            if member.name == SOURCE_MEMBER:
                font_bytes = tar.extractfile(member).read()
            elif member.name == LICENSE_MEMBER:
                license_text = tar.extractfile(member).read()
    if font_bytes is None or license_text is None:
        fail(f"{URL} has no {SOURCE_MEMBER} or {LICENSE_MEMBER}")
    return font_bytes, license_text


def build(font_bytes):
    font = TTFont(io.BytesIO(font_bytes), recalcTimestamp=False)
    upstream_copyright = font["name"].getDebugName(0)
    if not upstream_copyright:
        fail("the source font has no copyright notice (name ID 0)")

    options = subset.Options()
    options.layout_features = []          # no ligatures, no contextual alternates
    options.name_IDs = [0, 1, 2, 3, 4, 5, 6, 8, 9, 11, 12, 13, 14, 16, 17]
    options.name_languages = ["*"]
    options.notdef_outline = True
    options.glyph_names = False
    options.drop_tables += ["DSIG"]
    subsetter = subset.Subsetter(options)
    subsetter.populate(unicodes=[cp for a, b in UNICODE_RANGES for cp in range(a, b + 1)])
    subsetter.subset(font)

    names = font["name"]
    for rec in list(names.names):
        if rec.nameID in (1, 16):
            names.setName(FAMILY, rec.nameID, rec.platformID, rec.platEncID, rec.langID)
        elif rec.nameID == 4:
            names.setName(f"{FAMILY} Regular", 4, rec.platformID, rec.platEncID, rec.langID)
        elif rec.nameID == 6:
            names.setName(POSTSCRIPT, 6, rec.platformID, rec.platEncID, rec.langID)
        elif rec.nameID == 17:
            names.setName("Regular", 17, rec.platformID, rec.platEncID, rec.langID)
        elif rec.nameID == 3:
            unique = rec.toUnicode().replace(RESERVED, POSTSCRIPT.split("-")[0])
            names.setName(unique, 3, rec.platformID, rec.platEncID, rec.langID)
    return font, upstream_copyright


def check(font, upstream_copyright):
    errors = []
    cmap = font.getBestCmap()
    missing = [f"U+{ord(c):04X}" for c in CP437_GLYPHS if ord(c) not in cmap]
    if missing:
        errors.append(f"code page 437 characters not in the cmap: {' '.join(missing)}")
    for rec in font["name"].names:
        text = rec.toUnicode()
        if rec.nameID == 0:
            if text != upstream_copyright:
                errors.append(f"copyright notice changed: {text!r}")
        elif RESERVED in text:
            errors.append(f"name ID {rec.nameID} still says {RESERVED}: {text!r}")
    for nid in (1, 4, 6, 16):
        if not font["name"].getDebugName(nid):
            errors.append(f"name ID {nid} is missing")
    if font["name"].getDebugName(6) != POSTSCRIPT:
        errors.append(f"PostScript name is {font['name'].getDebugName(6)!r}, not {POSTSCRIPT}")
    for nid in (13, 14):
        if not font["name"].getDebugName(nid):
            errors.append(f"licence record (name ID {nid}) is missing")
    for tag in ("GSUB", "GPOS"):
        if tag in font and font[tag].table.FeatureList and font[tag].table.FeatureList.FeatureCount:
            errors.append(f"{tag} still has layout features")
    return errors


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--out", type=Path,
                        default=Path(__file__).resolve().parent.parent / "assets",
                        help="output directory (default: the repository's assets/)")
    args = parser.parse_args()

    font_bytes, license_text = download()
    font, upstream_copyright = build(font_bytes)
    errors = check(font, upstream_copyright)
    if errors:
        fail("the built font failed its checks:\n  " + "\n  ".join(errors))

    buf = io.BytesIO()
    font.save(buf)
    # Reload what was written, so the checks cover the saved bytes, not the object.
    saved = TTFont(io.BytesIO(buf.getvalue()))
    errors = check(saved, upstream_copyright)
    if errors:
        fail("the saved font failed its checks:\n  " + "\n  ".join(errors))

    args.out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.out) as tmp:
        tmp_font = Path(tmp) / FONT_NAME
        tmp_ofl = Path(tmp) / OFL_NAME
        tmp_font.write_bytes(buf.getvalue())
        tmp_ofl.write_bytes(license_text)
        tmp_font.replace(args.out / FONT_NAME)
        tmp_ofl.replace(args.out / OFL_NAME)
    print(f"wrote {args.out / FONT_NAME} ({len(buf.getvalue())} bytes, "
          f"sha256 {hashlib.sha256(buf.getvalue()).hexdigest()}) and {args.out / OFL_NAME}")
    print(f"from JuliaMono {VERSION}: {len(saved.getBestCmap())} codepoints, "
          f"{len(saved.getGlyphOrder())} glyphs")


if __name__ == "__main__":
    main()
