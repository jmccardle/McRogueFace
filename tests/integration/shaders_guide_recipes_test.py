"""docs/shaders.md (#731): every code fence runs, and does what the guide says it does.

Each ```python fence in docs/shaders.md must sit directly under a `<!-- recipe: NAME -->` marker.
For every marker this test executes the fence as written (a fresh namespace), then checks the
guide's claims by screenshot pixels. ```glsl fences are declarations shown for reading.

A fence with no marker, a marker with no driver below, or a driver whose marker is gone fails
the test: an unrun fence is a guide that teaches code nobody runs.
"""
import contextlib
import io
import re
import sys
from pathlib import Path

import mcrfpy

ROOT = Path(__file__).resolve().parent.parent.parent
GUIDE = ROOT / "docs" / "shaders.md"
MARKER_RE = re.compile(r"^<!-- recipe: (\w+) -->$")
W, H = mcrfpy.Window.get().game_resolution

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def fences(path):
    """{name: code} for the marked fences; an unmarked python fence fails."""
    lines = path.read_text(encoding="utf-8").splitlines()
    found = {}
    for i, line in enumerate(lines):
        if line == "```python":
            m = MARKER_RE.match(lines[i - 1]) if i else None
            if not m:
                failures.append(f"docs/shaders.md line {i + 1}: a python fence with no recipe marker")
                continue
            end = next((j for j in range(i + 1, len(lines)) if lines[j] == "```"), None)
            if end is None:
                failures.append(f"docs/shaders.md line {i + 1}: fence never closed")
                continue
            name = m.group(1)
            if name in found:
                failures.append(f"docs/shaders.md: recipe {name!r} twice")
            found[name] = "\n".join(lines[i + 1:end]) + "\n"
        elif line.startswith("<!-- recipe:") and not MARKER_RE.match(line):
            failures.append(f"docs/shaders.md line {i + 1}: malformed marker {line!r}")
        elif line.startswith("```") and line not in ("```", "```python", "```glsl"):
            failures.append(f"docs/shaders.md line {i + 1}: unexpected fence {line!r}")
    return found


def pixel(x, y):
    img = mcrfpy.Window.get().screenshot()
    i = (y * W + x) * 4
    return tuple(img[i:i + 3])


def near(a, b, tol=2):
    return all(abs(p - q) <= tol for p, q in zip(a, b))


def drive_first_shader(ns):
    got = pixel(120, 70)
    check(near(got, (76, 76, 76)), f"first_shader: the red panel draws grey (76, 76, 76): {got}")


def drive_uniforms(ns):
    check(near(pixel(70, 70), (255, 255, 0)), f"uniforms: left panel yellow: {pixel(70, 70)}")
    check(near(pixel(190, 70), (0, 255, 255)), f"uniforms: right panel cyan: {pixel(190, 70)}")


def drive_uv(ns):
    top, right = pixel(120, 21), pixel(218, 70)
    tr, bl = pixel(218, 21), pixel(21, 118)
    check(top[1] > 247 and top[2] == 0, f"uv: green along the top edge: {top}")
    check(right[0] > 247, f"uv: red along the right edge: {right}")
    check(tr[0] > 247 and tr[1] > 247, f"uv: yellow top-right: {tr}")
    check(max(bl) < 8, f"uv: black bottom-left: {bl}")


def drive_opacity(ns):
    got = pixel(70, 70)
    check(near(got, (127, 127, 255)), f"opacity: half white over blue (127, 127, 255): {got}")
    ns["ghost"].shader = None
    plain = pixel(70, 70)
    check(got == plain, f"opacity: the same as with no shader: {got} vs {plain}")


def drive_old_dialect(ns, printed):
    want = ("Shader(): 'gl_FragColor' (line 1) is from the old shader dialect; assign the result "
            "to mcrf_out. See docs/shaders.md for the migration table.")
    check(printed.strip() == want, f"old_dialect prints the documented message: {printed.strip()!r}")
    text = " ".join(GUIDE.read_text(encoding="utf-8").split())
    check(f"It prints `{want}`" in text, "old_dialect: the guide quotes the message exactly")


DRIVERS = {
    "first_shader": drive_first_shader,
    "uniforms": drive_uniforms,
    "uv": drive_uv,
    "opacity": drive_opacity,
    "old_dialect": drive_old_dialect,
}

recipes = fences(GUIDE)
for name in sorted(set(DRIVERS) - set(recipes)):
    failures.append(f"driver {name!r} has no recipe in docs/shaders.md")
for name, code in recipes.items():
    driver = DRIVERS.get(name)
    if driver is None:
        failures.append(f"recipe {name!r} has no driver")
        continue
    ns = {"__name__": f"recipe_{name}"}
    out = io.StringIO()
    try:
        with contextlib.redirect_stdout(out):
            exec(compile(code, f"docs/shaders.md:{name}", "exec"), ns)
    except Exception as e:  # noqa: BLE001  (a raising recipe is a failure to report)
        failures.append(f"recipe {name!r} raised {type(e).__name__}: {e}")
        continue
    if name == "old_dialect":
        driver(ns, out.getvalue())
    else:
        driver(ns)

if failures:
    print("FAIL:")
    for f in failures:
        print("  " + f)
    sys.exit(1)
print("PASS")
sys.exit(0)
