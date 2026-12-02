"""docs/3D_SYSTEM_GUIDE.md shows the code that the tests run, character for character.

Two kinds of code fence in the guide have a runnable source:

1. A fence under `<!-- snippet: NNN_name region=R -->` is region R of
   tests/snippets/NNN_name.py (marker lines removed, dedented: tools/snippet_regions.py, the
   rule the docs site injector uses). The snippet harness runs those files, and
   guide_3d_recipes_test.py drives their callbacks and checks what the guide says they do.
2. A fence under `<!-- source: PATH region=R -->` is region R of the file PATH (relative to
   the repository root), which the suite runs as a test.

A fence that differs from its source is a guide that teaches code nobody runs, so any
difference fails here, with a diff. Every ```python fence in the guide must be one of these.
"""
import difflib
import importlib.util
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
GUIDE = ROOT / "docs" / "3D_SYSTEM_GUIDE.md"
SNIPPETS = ROOT / "tests" / "snippets"

spec = importlib.util.spec_from_file_location("snippet_regions", ROOT / "tools" / "snippet_regions.py")
regions = importlib.util.module_from_spec(spec)
spec.loader.exec_module(regions)

MARKER_RE = re.compile(r"^<!-- (snippet|source): (\S+) region=(\S+) -->$")

failures = []
checked = []
lines = GUIDE.read_text(encoding="utf-8").splitlines()


def fence_after(i, what):
    if i >= len(lines) or lines[i] != "```python":
        failures.append(f"{what}: no ```python fence directly under it (line {i + 1})")
        return None
    for j in range(i + 1, len(lines)):
        if lines[j] == "```":
            return "".join(l + "\n" for l in lines[i + 1:j])
    failures.append(f"{what}: the fence opened on line {i + 1} is never closed")
    return None


sourced_fences = set()
for i, line in enumerate(lines):
    m = MARKER_RE.match(line)
    if not m:
        if line.startswith("<!-- snippet:") or line.startswith("<!-- source:"):
            failures.append(f"line {i + 1}: malformed marker {line!r} (every fence names a region)")
        continue
    kind, name, region = m.groups()
    what = f"line {i + 1} ({name} region={region})"
    path = SNIPPETS / f"{name}.py" if kind == "snippet" else ROOT / name
    if not path.exists():
        failures.append(f"{what}: no file {path.relative_to(ROOT)}")
        continue
    fence = fence_after(i + 1, what)
    if fence is None:
        continue
    sourced_fences.add(i + 1)
    try:
        source = regions.region_text(path.read_text(encoding="utf-8"), region)
    except (KeyError, regions.RegionError) as e:
        failures.append(f"{what}: {e}")
        continue
    if fence != source:
        diff = "".join(difflib.unified_diff(source.splitlines(keepends=True),
                                            fence.splitlines(keepends=True),
                                            str(path.relative_to(ROOT)), "guide fence"))
        failures.append(f"{what} differs from {path.relative_to(ROOT)}:\n{diff}")
    checked.append(f"{path.stem}:{region}")

# No unsourced Python: a ```python fence must sit directly under a marker.
for i, line in enumerate(lines):
    if line == "```python" and i not in sourced_fences:
        failures.append(f"line {i + 1}: a ```python fence with no snippet/source marker above it")

if len(checked) < 20:
    failures.append(f"only {len(checked)} sourced fences found; the guide has lost its examples")

if failures:
    for f in failures:
        print(f"FAIL: {f}")
    sys.exit(1)
print(f"PASS: {len(checked)} fences match their sources")
sys.exit(0)
