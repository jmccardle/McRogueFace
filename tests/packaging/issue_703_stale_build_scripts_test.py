"""#703: build/scripts is replaced by src/scripts, never merged into.

The build used to copy src/scripts over build/scripts with copy_directory, which never
deletes: after the Crypt of Sokoban modules left src/scripts, every existing build dir
still held them, and `mcrf_project package-engine` (which packages build/scripts) shipped
them. This plants a stale module and a stale package in build/scripts, runs the build's
mcrf_scripts target (no relink needed) and requires build/scripts to equal src/scripts.

A packaging test because it is the package's content that is at stake, and because it
writes into build/ (packaging tests run serially).
"""
import filecmp
import shutil
import subprocess
import sys
from pathlib import Path

from _builds import ENGINE_DIR as BUILD, ROOT  # the build under test (#731)
SRC = ROOT / "src" / "scripts"
DEST = BUILD / "scripts"


def fail(msg):
    print("FAIL: " + msg)
    sys.exit(1)


def tree(root):
    # cookbook/recipes/ is generated into the build from tests/snippets (#720); it has no
    # counterpart in src/scripts and tests/integration/cookbook_manifest_test.py holds it
    # to the manifest.
    return sorted(p.relative_to(root).as_posix() for p in root.rglob("*")
                  if "__pycache__" not in p.parts
                  and p.relative_to(root).parts[:2] != ("cookbook", "recipes"))


if not (BUILD / "CMakeCache.txt").is_file():
    fail("%s is not a configured build directory (run make)" % BUILD)
cmake = shutil.which("cmake")
if cmake is None:
    fail("cmake is not on PATH")

DEST.mkdir(exist_ok=True)
(DEST / "stale703_module.py").write_text("raise RuntimeError('stale #703 module shipped')\n")
(DEST / "stale703_pkg").mkdir(exist_ok=True)
(DEST / "stale703_pkg" / "__init__.py").write_text("")

res = subprocess.run([cmake, "--build", str(BUILD), "--target", "mcrf_scripts"],
                     capture_output=True, text=True, timeout=600)
if res.returncode != 0:
    fail("cmake --build --target mcrf_scripts failed:\n%s%s" % (res.stdout[-2000:], res.stderr[-2000:]))

leftovers = [p for p in ("stale703_module.py", "stale703_pkg") if (DEST / p).exists()]
if leftovers:
    fail("build/scripts kept files src/scripts does not have: %s" % leftovers)

if tree(DEST) != tree(SRC):
    fail("build/scripts %s != src/scripts %s" % (tree(DEST), tree(SRC)))
for rel in tree(SRC):
    if (SRC / rel).is_file() and not filecmp.cmp(SRC / rel, DEST / rel, shallow=False):
        fail("build/scripts/%s differs from src/scripts/%s" % (rel, rel))

print("PASS")
sys.exit(0)
