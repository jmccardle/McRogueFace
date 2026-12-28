"""#813: tools/release.sh rebuilds, tests and deploys the site's playground for a FINAL release
only, after the tag, and verifies the deployed build's version; the playground page shows the
engine's own version. A structural check of the script (a release is too heavy to run)."""
import re, sys
from pathlib import Path

root = Path(__file__).resolve().parents[2]
rel = (root / "tools/release.sh").read_text()
shell = (root / "src/shell.html").read_text()

def idx(needle, start=0):
    i = rel.find(needle, start)
    assert i >= 0, f"release.sh lacks: {needle}"
    return i

tag = idx("git tag \"$VERSION\"")
site = idx("tools/build_library.py --ref", tag)
mk = idx("make playground\n", site)
tw = idx("make test-wasm", mk)
dp = idx("make deploy-playground SITE_DIR=", tw)
ver = idx('--expect-version "$VERSION"', dp)
nxt = idx('step next', ver)
assert tag < site < mk < tw < dp < ver < nxt

# Only for a final release: the playground steps sit inside the non-pre-release branch.
branch = rel[idx('if [ "$PRERELEASE" = 1 ]; then\n    step site'):nxt]
assert branch.index("else") < branch.index("make playground"), "playground step is not in the final-release branch"

# Preflight: SITE_DIR/playground must exist before anything is built.
assert idx('$SITE_DIR/playground" ] || die') < idx("step bump")

# The page reads the version from the engine.
assert "id=\"engineVersion\"" in shell and "mcrfpy.__version__" in shell
print("PASS")
sys.exit(0)
