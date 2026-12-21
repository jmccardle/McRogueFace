"""#731: the engine shader dialect (docs/shaders.md), on whatever device this build has.

- A source written in the dialect compiles: it reads mcrf_texture, mcrf_uv and mcrf_color and
  writes mcrf_out, all declared by the device's prologue; Shader.source is the user's text only.
- mcrf_uv is 0..1 across the drawable, x left to right, y 1 at the TOP (Q6: as gl_FragCoord).
- A compile error's line numbers are the user's (the prologue ends with a #line directive).
- Every construct of the old desktop dialect is a ValueError before compiling, naming the
  construct, its line and its replacement; the same words in a comment, or inside a longer
  identifier, are not.
"""
import re
import sys

import mcrfpy

W, H = mcrfpy.Window.get().game_resolution
failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def pixel(img, x, y):
    i = (y * W + x) * 4
    return tuple(img[i:i + 3])


# 1. The dialect compiles; the source is kept as written.
SRC = "void main() {\n    mcrf_out = texture(mcrf_texture, mcrf_uv) * mcrf_color;\n}\n"
s = mcrfpy.Shader(SRC)
check(s.is_valid, "a dialect shader compiles")
check(s.source == SRC, "Shader.source is the user's source, without the prologue")

# 2. mcrf_uv: x 0 at the left, y 1 at the top of the drawable.
scene = mcrfpy.Scene("dialect")
scene.activate()
f = mcrfpy.Frame(pos=(20, 20), size=(200, 100), fill_color=(255, 255, 255))
f.shader = mcrfpy.Shader("void main() { mcrf_out = vec4(mcrf_uv.x, mcrf_uv.y, 0.0, 1.0); }")
scene.children.append(f)
img = mcrfpy.Window.get().screenshot()
tl, tr, bl = pixel(img, 21, 21), pixel(img, 218, 21), pixel(img, 21, 118)
check(tl[0] < 8 and tl[1] > 247, f"top-left: uv = (0, 1): {tl}")
check(tr[0] > 247 and tr[1] > 247, f"top-right: uv = (1, 1): {tr}")
check(bl[0] < 8 and bl[1] < 8, f"bottom-left: uv = (0, 0): {bl}")

# 3. Error lines are the user's: the error is on line 3.
try:
    mcrfpy.Shader("void main() {\n    float a = 1.0;\n    this is not glsl;\n}\n")
    check(False, "a bad source raises")
except ValueError as e:
    msg = str(e)
    check(msg.startswith("Shader compilation failed:"), f"compile error is the driver's: {msg[:60]!r}")
    check(re.search(r"\b0:3\b", msg) is not None, f"the log names line 3 (the user's): {msg!r}")

# 4. Old constructs: refused before compiling, with what to write instead.
OLD = [
    ("void main() { gl_FragColor = vec4(1.0); }", "'gl_FragColor' (line 1)", "mcrf_out"),
    ("void main() {\n  mcrf_out = vec4(gl_TexCoord[0].xy, 0.0, 1.0);\n}", "'gl_TexCoord' (line 2)", "mcrf_uv"),
    ("void main() { mcrf_out = gl_Color; }", "'gl_Color' (line 1)", "mcrf_color"),
    ("void main() { mcrf_out = texture2D(mcrf_texture, mcrf_uv); }", "'texture2D' (line 1)", "texture("),
    ("uniform sampler2D texture;\nvoid main() { mcrf_out = vec4(1.0); }", "'uniform sampler2D texture' (line 1)",
     "mcrf_texture"),
    ("uniform  sampler2D\n  texture ;\nvoid main() { mcrf_out = vec4(1.0); }", "'uniform sampler2D texture' (line 1)",
     "mcrf_texture"),
    ("#version 120\nvoid main() { mcrf_out = vec4(1.0); }", "'#version' (line 1)", "remove it"),
    # the first one by position is named
    ("uniform float k;\nvoid main() {\n  vec4 c = texture2D(mcrf_texture, mcrf_uv);\n  gl_FragColor = c;\n}",
     "'texture2D' (line 3)", "texture("),
]
for src, named, instead in OLD:
    try:
        mcrfpy.Shader(src)
        check(False, f"old construct refused: {src!r}")
    except ValueError as e:
        msg = str(e)
        check(named in msg and instead in msg and "docs/shaders.md" in msg and
              not msg.startswith("Shader compilation failed"), f"{named}: {msg!r}")

# ...but not in comments, and not inside a longer identifier.
for src in [
    "// was: gl_FragColor = texture2D(texture, gl_TexCoord[0].xy) * gl_Color;\n"
    "void main() { mcrf_out = texture(mcrf_texture, mcrf_uv) * mcrf_color; }",
    "/* #version 120\n   uniform sampler2D texture; */\nvoid main() { mcrf_out = vec4(1.0); }",
    "uniform float my_gl_Color_amount;\nvoid main() { mcrf_out = vec4(my_gl_Color_amount); }",
]:
    try:
        check(mcrfpy.Shader(src).is_valid, f"accepted: {src.splitlines()[0]!r}")
    except ValueError as e:
        check(False, f"accepted: {src.splitlines()[0]!r}: {e}")

if failures:
    print(f"FAIL: {len(failures)}")
    sys.exit(1)
print("PASS")
sys.exit(0)
