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
  4. fits code page 437 into one cell, so Texture.from_font clips none of it: the ascent and
     descent (hhea, OS/2 typo and win) are widened to the tallest CP437 glyphs, and the few
     glyphs wider than the advance (onequarter, onehalf, the up triangle, the top integral)
     are moved or narrowed into it, their hinting dropped. The integral halves (U+2320/U+2321)
     are the exception: they are drawn joining across rows, so instead of stretching every
     line to hold them they are fitted into the cell with each stem reaching the edge where it
     meets the other half (the top half's at the descent, the bottom half's at the ascent). Box
     drawing and block elements (U+2500-U+259F) are left alone: the engine stretches those
     to the cell;
  5. checks that every code page 437 character (CP437_GLYPHS) is in the cmap and inside the
     cell, and that no name record but the copyright notice (ID 0) contains "JuliaMono";
  6. writes the font and the OFL text into the output directory (default: assets/).

Coverage note: UNICODE_RANGES deliberately covers more than the brief's range list (#685
review): Cyrillic, Latin Extended Additional, Spacing Modifier Letters, Letterlike Symbols,
Control Pictures, Powerline symbols, Symbols for Legacy Computing, and the replacement
character, on top of the brief's ranges. The built font is 794 KB against the brief's ~584 KB
estimate, and every WASM build and new project carries it. Nothing the old JetBrains Mono
covered is lost (verified in the #685 review).

The output is deterministic (the head table keeps the upstream timestamp): rerunning it on the
same pin with the same fontTools reproduces the committed file byte for byte. main() enforces
both pins: it refuses to run under another fontTools version, and it refuses to write a font
whose sha256 is not EXPECTED_SHA256, so a drifting rebuild is noticed instead of silently
committed. To move either pin, update FONTTOOLS_VERSION and EXPECTED_SHA256 together, rerun,
and check the TerminalLayer / Caption tests that measure the font.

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
    import fontTools
    from fontTools import subset
    from fontTools.ttLib import TTFont
    from fontTools.ttLib.tables import ttProgram
except ImportError:
    sys.exit("build_font.py needs fontTools: pip install fonttools")

FONTTOOLS_VERSION = "4.57.0"
EXPECTED_SHA256 = "bd2533733d98bd02a064c2109f9ddc5915b0d9b064cdaa142dcc15b739d4de24"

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

# Texture.from_font stretches these to the cell (is_cell_filling_codepoint), so they may overhang.
STRETCHED = range(0x2500, 0x25A0)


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
    fit_cp437(font)
    return font, upstream_copyright


def cp437_outlines(font):
    """(codepoint, glyph name, glyph) for each CP437 character with an outline to fit."""
    cmap = font.getBestCmap()
    glyf = font["glyf"]
    for c in CP437_GLYPHS:
        cp = ord(c)
        if cp in STRETCHED or cp not in cmap:
            continue
        glyph = glyf[cmap[cp]]
        if glyph.numberOfContours == 0:
            continue
        glyph.recalcBounds(glyf)
        yield cp, cmap[cp], glyph


def fit_cp437(font):
    glyf, hmtx = font["glyf"], font["hmtx"]
    # Horizontally: move a glyph into [0, advance], narrowing it if it is wider than that.
    for cp, name, glyph in cp437_outlines(font):
        advance = hmtx[name][0]
        if glyph.xMin >= 0 and glyph.xMax <= advance:
            continue
        if glyph.isComposite():
            fail(f"U+{cp:04X} ({name}) overhangs its advance and is a composite glyph")
        width = glyph.xMax - glyph.xMin
        scale = min(1.0, advance / width)
        left = min(max(glyph.xMin, 0), advance - width * scale)
        coords = glyph.coordinates
        x0 = glyph.xMin
        for i, (x, y) in enumerate(coords):
            coords[i] = (round(left + (x - x0) * scale), y)
        glyph.program = ttProgram.Program()
        glyph.program.fromBytecode(b"")
        glyph.recalcBounds(glyf)
        # Rounding can leave a unit over; the check below catches anything it misses.
        if glyph.xMax > advance:
            coords.translate((advance - glyph.xMax, 0))
            glyph.recalcBounds(glyf)
        hmtx[name] = (advance, glyph.xMin)
    # Vertically: the ascent and descent take in the tallest glyphs, unscaled — except the
    # integral halves, which are drawn joining across rows and must not stretch every line.
    halves = (0x2320, 0x2321)
    others = [(cp, name, g) for cp, name, g in cp437_outlines(font) if cp not in halves]
    ascent = max([font["hhea"].ascent] + [g.yMax for _, _, g in others])
    descent = min([font["hhea"].descent] + [g.yMin for _, _, g in others])
    # Squash each half into the cell, anchored on the side where it meets the other half: the
    # top half (U+2320, hook up, stem down) keeps its stem's end at the descent, so it joins the
    # bottom half in the row below; the bottom half (U+2321, stem up, hook down) keeps its stem's
    # end at the ascent. Each scales only if taller than the cell. Hinting is dropped, as in the
    # horizontal fit.
    for cp, name, glyph in cp437_outlines(font):
        if cp not in halves:
            continue
        if glyph.isComposite():
            fail(f"U+{cp:04X} ({name}) is a composite glyph; cannot squash it into the cell")
        height = glyph.yMax - glyph.yMin
        cell = ascent - descent
        scale = min(1.0, cell / height) if height > 0 else 1.0
        y_max, y_min = glyph.yMax, glyph.yMin
        coords = glyph.coordinates
        for i, (x, y) in enumerate(coords):
            if cp == 0x2320:
                coords[i] = (x, round(descent + (y - y_min) * scale))
            else:
                coords[i] = (x, round(ascent - (y_max - y) * scale))
        glyph.program = ttProgram.Program()
        glyph.program.fromBytecode(b"")
        glyph.recalcBounds(glyf)
    font["hhea"].ascent, font["hhea"].descent = ascent, descent
    os2 = font["OS/2"]
    os2.sTypoAscender, os2.sTypoDescender = ascent, descent
    os2.usWinAscent = max(os2.usWinAscent, ascent)
    os2.usWinDescent = max(os2.usWinDescent, -descent)


def check(font, upstream_copyright):
    errors = []
    cmap = font.getBestCmap()
    missing = [f"U+{ord(c):04X}" for c in CP437_GLYPHS if ord(c) not in cmap]
    if missing:
        errors.append(f"code page 437 characters not in the cmap: {' '.join(missing)}")
    ascent, descent = font["hhea"].ascent, font["hhea"].descent
    if (font["OS/2"].sTypoAscender, font["OS/2"].sTypoDescender) != (ascent, descent):
        errors.append("OS/2 typo ascender/descender differ from hhea")
    for cp, name, glyph in cp437_outlines(font):
        advance = font["hmtx"][name][0]
        if glyph.xMin < 0 or glyph.xMax > advance or glyph.yMin < descent or glyph.yMax > ascent:
            errors.append(f"U+{cp:04X} ({name}) is outside the cell: bounds "
                          f"({glyph.xMin}, {glyph.yMin}, {glyph.xMax}, {glyph.yMax}), "
                          f"advance {advance}, ascent {ascent}, descent {descent}")
    # The integral halves join across rows: the top half's stem must reach the cell bottom,
    # the bottom half's stem the cell top. "Inside the cell" alone does not prove that.
    outlines = {cp: glyph for cp, _, glyph in cp437_outlines(font)}
    for cp, edge, want, label in ((0x2320, "yMin", descent, "descent"),
                                  (0x2321, "yMax", ascent, "ascent")):
        got = getattr(outlines[cp], edge)
        if got != want:
            errors.append(f"U+{cp:04X} {edge} is {got}, not the {label} {want}: the integral "
                          "halves would not join across rows")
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

    if fontTools.version != FONTTOOLS_VERSION:
        fail(f"fontTools {fontTools.version}, expected {FONTTOOLS_VERSION}: the subset output "
             "drifts between versions. To move, update FONTTOOLS_VERSION and EXPECTED_SHA256 "
             "together and rerun.")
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
    digest = hashlib.sha256(buf.getvalue()).hexdigest()
    if digest != EXPECTED_SHA256:
        fail(f"built font sha256 {digest}, expected {EXPECTED_SHA256}: fontTools or the pin "
             "drifted. To move, update FONTTOOLS_VERSION and EXPECTED_SHA256 together.")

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
