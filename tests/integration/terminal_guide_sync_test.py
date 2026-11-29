"""docs/terminal.md shows the code that the tests run, character for character.

The TerminalLayer guide carries two kinds of code fence that have a runnable source:

1. A fence under `<!-- snippet: NNN_name region=R -->` is region R of
   tests/snippets/NNN_name.py (marker lines removed, dedented: tools/snippet_regions.py,
   the same rule the docs site injector uses). The snippet harness runs those files, and
   terminal_guide_recipes_test.py drives their callbacks.
2. The listing in section 5.2 ("A real program on a PTY") is region `guide` of
   tests/demo/terminal_pty_demo.py, which terminal_pty_test.py runs.

A fence that differs from its source is a guide that teaches code nobody runs, so any
difference fails here, with a diff. Fix the guide (or the source) so they agree.
"""
import difflib
import importlib.util
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
GUIDE = ROOT / "docs" / "terminal.md"
SNIPPETS = ROOT / "tests" / "snippets"
DEMO = ROOT / "tests" / "demo" / "terminal_pty_demo.py"
PTY_HEADING = "### 5.2 "

spec = importlib.util.spec_from_file_location("snippet_regions", ROOT / "tools" / "snippet_regions.py")
regions = importlib.util.module_from_spec(spec)
spec.loader.exec_module(regions)

MARKER_RE = re.compile(r"^<!-- snippet: (\S+)(?: region=(\S+))? -->$")

failures = []


def fence_after(lines, i, what):
    """The body of the ```python fence that starts on line i (0-based), as text."""
    if i >= len(lines) or lines[i] != "```python":
        failures.append(f"{what}: no ```python fence directly under it (line {i + 1})")
        return None
    for j in range(i + 1, len(lines)):
        if lines[j] == "```":
            return "".join(l + "\n" for l in lines[i + 1:j])
    failures.append(f"{what}: the fence opened on line {i + 1} is never closed")
    return None


def compare(fence, source, what, source_name):
    if fence != source:
        diff = "".join(difflib.unified_diff(source.splitlines(keepends=True),
                                            fence.splitlines(keepends=True),
                                            source_name, "docs/terminal.md fence"))
        failures.append(f"{what} differs from {source_name}:\n{diff}")


lines = GUIDE.read_text(encoding="utf-8").splitlines()

# 1. every snippet-marked fence equals its snippet region
checked = []
for i, line in enumerate(lines):
    m = MARKER_RE.match(line)
    if not m:
        if line.startswith("<!-- snippet:"):
            failures.append(f"line {i + 1}: malformed snippet marker {line!r}")
        continue
    name, region = m.group(1), m.group(2)
    what = f"line {i + 1} ({name} region={region})"
    if region is None:
        failures.append(f"{what}: every guide fence names a region")
        continue
    path = SNIPPETS / f"{name}.py"
    if not path.exists():
        failures.append(f"{what}: no file {path.relative_to(ROOT)}")
        continue
    fence = fence_after(lines, i + 1, what)
    if fence is None:
        continue
    try:
        source = regions.region_text(path.read_text(encoding="utf-8"), region)
    except (KeyError, regions.RegionError) as e:
        failures.append(f"{what}: {e}")
        continue
    compare(fence, source, what, str(path.relative_to(ROOT)))
    checked.append(f"{name}:{region}")

if not checked:
    failures.append("no snippet-marked fence found in docs/terminal.md")

# 2. the section 5.2 listing equals the demo's `guide` region
heading = [i for i, l in enumerate(lines) if l.startswith(PTY_HEADING)]
if len(heading) != 1:
    failures.append(f"expected one heading starting {PTY_HEADING!r}, found {len(heading)}")
else:
    start = next((i for i in range(heading[0] + 1, len(lines))
                  if lines[i] == "```python" or lines[i].startswith("## ")), None)
    if start is None or lines[start] != "```python":
        failures.append("section 5.2 has no ```python fence")
    else:
        fence = fence_after(lines, start, "section 5.2")
        if fence is not None:
            source = regions.region_text(DEMO.read_text(encoding="utf-8"), "guide")
            compare(fence, source, "section 5.2 listing", str(DEMO.relative_to(ROOT)))
            checked.append("terminal_pty_demo:guide")

if failures:
    for f in failures:
        print(f"FAIL: {f}")
    sys.exit(1)
print(f"PASS: {len(checked)} fences match their sources: {', '.join(checked)}")
sys.exit(0)
