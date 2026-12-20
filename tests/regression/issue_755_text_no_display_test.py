"""#755 S7: text is laid out and measured on the CPU (render/text/: Font, GlyphCache, TextLayout),
so a Caption's size, bounds, advance and baseline need no display and no GL context (#451 for
text). Only drawing makes the glyph page a texture.

A child process with DISPLAY removed builds and measures a set of captions; under the SFML build
any GL use there would abort (SFML opens the X display for a context). The parent measures the
same captions with a display, then draws them, and the numbers must be the same: measuring is
the same computation with or without a device, and drawing changes nothing it measured.
"""
import os
import subprocess
import sys

import mcrfpy
from mcrfpy import automation

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


SPECS = r'''[
    dict(text="Hello, McRogueFace!", font_size=16),
    dict(text="Wy AV To LT", font_size=24, outline=2),
    dict(text="two\nlines\tand tabs  ", font_size=13),
    dict(text="\u2554\u2550\u2557 \u00e9\u00fc \u2026", font_size=20, baseline=mcrfpy.TextBaseline.BASELINE),
    dict(text="A", font_size=48, outline=0.5, baseline=mcrfpy.TextBaseline.EM_TOP),
    dict(text="", font_size=12),
    dict(text="size zero", font_size=0),
]'''

MEASURE_ROW = r'''
def measure(i, c):
    b, g = c.bounds, c.global_bounds
    return repr((i, c.w, c.h, c.advance, c.baseline_y, tuple(c.size),
                 tuple(b[0]) + tuple(b[1]), tuple(g[0]) + tuple(g[1])))
'''

MEASURE = "import mcrfpy\n" + MEASURE_ROW + "specs = " + SPECS + r'''
for i, spec in enumerate(specs):
    print("ROW", measure(i, mcrfpy.Caption(pos=(10.5 + i, 7.25 * i), **spec)))
'''


def rows_of(text):
    return [line[4:] for line in text.splitlines() if line.startswith("ROW ")]


# 1. No display: the child measures.
env = {k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY")}
env["ALSOFT_DRIVERS"] = "null"
env["SDL_AUDIO_DRIVER"] = "dummy"
try:
    out = subprocess.run([sys.executable, "-c", MEASURE], capture_output=True, text=True,
                         timeout=60, env=env, cwd=os.path.dirname(sys.executable))
except subprocess.TimeoutExpired:
    out = None
child = rows_of(out.stdout) if out else []
check(out is not None and out.returncode == 0,
      "captions are made and measured with no display (rc=%s)%s"
      % (out and out.returncode, "" if out is None or out.returncode == 0 else "\n" + out.stderr[-1500:]))
check(len(child) == 7, "the child measured all 7 captions (%d)" % len(child))
check(out is not None and "Aborted" not in out.stderr and "needs a display" not in out.stderr,
      "nothing asked for a display")

# 2. With a display: the same numbers, before and after the captions are drawn.
exec(MEASURE_ROW)
specs = eval(SPECS)
scene = mcrfpy.Scene("s755_text")
captions = []
for i, spec in enumerate(specs):
    c = mcrfpy.Caption(pos=(10.5 + i, 7.25 * i), **spec)
    captions.append(c)
    scene.children.append(c)
before = [measure(i, c) for i, c in enumerate(captions)]
check(before == child, "measuring with a display gives the same numbers as without one")
for a, b in zip(child, before):
    if a != b:
        print("     no display:", a)
        print("     display:   ", b)
mcrfpy.current_scene = scene
automation.screenshot("issue_755_text_no_display.png")   # draws: the pages become textures
os.remove("issue_755_text_no_display.png")
after = [measure(i, c) for i, c in enumerate(captions)]
check(after == child, "drawing changes nothing that was measured")
check(captions[0].w > 0 and captions[0].h > 0, "a caption has a size")
check(captions[5].w == 0 and captions[5].advance == 0, "the empty caption has none")

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
