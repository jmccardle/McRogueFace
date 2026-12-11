"""#707: the CPython -dev package list lives in tools/cpython_required_modules.tsv; the
docs, the no-root fetch script and the clean-distro gate must agree with it."""
import pathlib, sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))


def fail(msg):
    print("FAIL: " + msg)
    sys.exit(1)


rows = [l.split("\t") for l in (ROOT / "tools/cpython_required_modules.tsv").read_text().splitlines()
        if l.strip() and not l.startswith("#")]
if not rows or any(len(r) != 3 for r in rows):
    fail("every row of cpython_required_modules.tsv needs 3 tab-separated columns")
dev = {r[1] for r in rows}
runtime = {r[2] for r in rows if r[2] != "-"}

import smoke_package  # noqa: E402
if runtime != set(smoke_package.STDLIB_PACKAGES.split()):
    fail("runtime column %s != smoke_package.STDLIB_PACKAGES %s"
         % (sorted(runtime), sorted(smoke_package.STDLIB_PACKAGES.split())))

doc = (ROOT / "BUILD_FROM_SOURCE.md").read_text()
apt = doc[doc.index("sudo apt install"):doc.index("make deps")]
for p in sorted(dev):
    if p not in apt.split():
        fail("BUILD_FROM_SOURCE.md's apt line lacks %s" % p)

if "cpython_required_modules.tsv" not in (ROOT / "tools/fetch_dev_headers.sh").read_text():
    fail("fetch_dev_headers.sh does not read cpython_required_modules.tsv")
if "cpython_required_modules.tsv" not in (ROOT / "tools/build_python.sh").read_text():
    fail("build_python.sh does not read cpython_required_modules.tsv")
print("PASS")
sys.exit(0)
