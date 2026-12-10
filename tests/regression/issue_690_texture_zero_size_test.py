"""Regression test for #690: Texture(path, 0, 0) divided by the sprite size.

Before the fix, mcrfpy.Texture(path, 0, 0) computed image_width / sprite_width and
killed the process with SIGFPE. Every way of making a Texture from a sprite size
(the constructor, from_bytes, composite) now applies one rule: a sprite size must be
at least 1x1 and no larger than the image, else ValueError, naming the size and the
image's size.
"""
import sys
import mcrfpy

PATH = "assets/kenney_tinydungeon.png"   # 192x176
failures = []


def expect_value_error(label, make, *needles):
    try:
        make()
    except ValueError as e:
        msg = str(e)
        for n in needles:
            if n not in msg:
                failures.append(f"{label}: message {msg!r} lacks {n!r}")
        return
    except Exception as e:
        failures.append(f"{label}: raised {type(e).__name__}: {e}, expected ValueError")
        return
    failures.append(f"{label}: no exception, expected ValueError")


# The constructor: zero (the crash), negative, larger than the image.
for w, h in [(0, 0), (0, 16), (16, 0), (-16, 16), (16, -1), (193, 16), (16, 177)]:
    expect_value_error(f"Texture({w}, {h})", lambda w=w, h=h: mcrfpy.Texture(PATH, w, h),
                       f"{w}x{h}", "192x176")

# Keyword form too.
expect_value_error("Texture(kw 0x0)",
                   lambda: mcrfpy.Texture(PATH, sprite_width=0, sprite_height=0), "0x0")

# The whole image as one sprite is valid; so is the usual 16x16.
t = mcrfpy.Texture(PATH, 192, 176)
if (t.sheet_width, t.sheet_height) != (1, 1):
    failures.append(f"Texture(192, 176): sheet {t.sheet_width}x{t.sheet_height}, expected 1x1")
t = mcrfpy.Texture(PATH, 16, 16)
if (t.sheet_width, t.sheet_height) != (12, 11):
    failures.append(f"Texture(16, 16): sheet {t.sheet_width}x{t.sheet_height}, expected 12x11")

# A missing file is still an I/O error, not a size error.
try:
    mcrfpy.Texture("assets/no_such_file_690.png", 16, 16)
    failures.append("missing file: no exception")
except OSError:
    pass
except Exception as e:
    failures.append(f"missing file: raised {type(e).__name__}: {e}, expected OSError")

# The factories follow the same rule.
data = bytes(32 * 16 * 4)
for w, h in [(0, 0), (0, 16), (-1, 16), (33, 16)]:
    expect_value_error(f"from_bytes({w}, {h})",
                       lambda w=w, h=h: mcrfpy.Texture.from_bytes(data, 32, 16, w, h),
                       f"{w}x{h}", "32x16")
for w, h in [(0, 0), (16, 0), (16, 177)]:
    expect_value_error(f"composite({w}, {h})",
                       lambda w=w, h=h: mcrfpy.Texture.composite([t], w, h),
                       f"{w}x{h}", "192x176")

if failures:
    for f in failures:
        print("FAIL:", f)
    sys.exit(1)
print("PASS")
sys.exit(0)
