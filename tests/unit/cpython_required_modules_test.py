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
# build_python.sh enforces the list: its check, run on a fake pybuilddir, passes with every
# module present and fails, naming the module, with one missing.
import re, subprocess, tempfile  # noqa: E402
build_python = ROOT / "tools/build_python.sh"
src = build_python.read_text()
if not re.search(r'^check_required_modules "\$PYBUILDDIR"', src, re.M):
    fail("build_python.sh's build path does not call check_required_modules on its pybuilddir")


def check(ext_dir):
    return subprocess.run(["bash", str(build_python), "--check-modules", str(ext_dir)],
                          capture_output=True, text=True, timeout=30)


with tempfile.TemporaryDirectory() as d:
    ext = pathlib.Path(d)
    for r in rows:
        (ext / ("%s.cpython-315-x86_64-linux-gnu.so" % r[0])).touch()
    res = check(ext)
    if res.returncode != 0:
        fail("--check-modules rejected a complete dir: %s" % res.stderr)
    victim = rows[0][0]
    (ext / ("%s.cpython-315-x86_64-linux-gnu.so" % victim)).unlink()
    res = check(ext)
    if res.returncode == 0:
        fail("--check-modules accepted a dir without %s" % victim)
    if victim not in res.stderr or rows[0][1] not in res.stderr:
        fail("--check-modules did not name %s / %s: %s" % (victim, rows[0][1], res.stderr))
    if "tools/build_python.sh --clean" not in res.stderr:
        fail("--check-modules does not say how to rebuild CPython: %s" % res.stderr)
# #713: with MCRF_SYSROOT the build must point configure at the sysroot for every module in
# the list, not just zstd/uuid: pkg-config (hermetic LIBDIR + SYSROOT_DIR) and CPPFLAGS/LDFLAGS.
block = src[src.index('if [ -n "${MCRF_SYSROOT:-}" ]'):src.index('if [ ! -f Makefile ]')]
for var in ("PKG_CONFIG_LIBDIR", "PKG_CONFIG_SYSROOT_DIR", "CPPFLAGS", "LDFLAGS"):
    if not re.search(r"^\s*export %s=" % var, block, re.M):
        fail("build_python.sh's MCRF_SYSROOT block does not export %s" % var)
if "MCRF_SYSROOT" not in res.stderr or "--clean" not in res.stderr:
    fail("--check-modules message lacks the no-root recipe / --clean: %s" % res.stderr)
# The script runs under `set -u`: a variable used after the build must be assigned first (the
# --check-modules refactor deleted PYBUILDDIR's assignment, so every build died at staging).
assign = re.search(r"^PYBUILDDIR=", src, re.M)
use = re.search(r"\$\{?PYBUILDDIR\b", src)
if use and (not assign or assign.start() > use.start()):
    fail("build_python.sh uses $PYBUILDDIR before assigning it (set -u aborts the build)")
print("PASS")
sys.exit(0)
