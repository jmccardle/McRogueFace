"""Every package carries the license notices, and THIRD_PARTY_LICENSES.md covers what it ships.

Packages used to ship no license file at all, and THIRD_PARTY_LICENSES.md (then part of
LICENSE.md) named libtcod 1.23.1, SFML 2.5.1 and Python 3.11.1, none of which shipped any more,
and nothing for Dear ImGui, the bundled libFLAC, the Windows DLLs or the web build.

  1. THIRD_PARTY_LICENSES.md is consistent: every shipped-libraries row names a summary entry,
     and every entry has its section
  2. a real Linux package (mcrf_project package-engine) has LICENSE.md and
     THIRD_PARTY_LICENSES.md at its root, byte-identical to this tree's, and every shared
     library in it (lib/, extension modules included) is covered by a shipped-libraries row
  3. the gate has teeth: with the libFLAC row removed the check names lib/libFLAC.so.*, and
     with the `flac` summary entry removed it names that entry
  4. the summary's CPython version is the engine's, and CPython's own LICENSE (when the
     modules/cpython submodule is checked out) is reproduced unchanged

The Windows package is checked by license_notices_windows_test.py, the web zip by
web_package_test.py; tools/smoke_package.py runs the same check on every release artifact.
"""
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ENGINE = ROOT / "build" / "mcrogueface"
sys.path.insert(0, str(ROOT / "tools"))
import license_notices as ln  # noqa: E402

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


doc = ln.DOC.read_text(encoding="utf-8")

print("1. THIRD_PARTY_LICENSES.md is consistent")
problems = ln.doc_problems(doc)
check(not problems, "summary, shipped-libraries table and sections agree%s"
      % "".join("\n    " + p for p in problems))

print("2. the Linux package carries the notices and covers every library")
with tempfile.TemporaryDirectory() as tmp:
    out = Path(tmp) / "out"
    r = subprocess.run([str(ENGINE), "-m", "mcrf_project", "package-engine",
                        "--version", "0.0.0-test", "--out", str(out)],
                       capture_output=True, text=True, timeout=170)
    if r.returncode != 0:
        print("FAIL: package-engine failed:\n" + r.stdout + r.stderr)
        sys.exit(1)
    with tarfile.open(out / "McRogueFace-0.0.0-test-Linux.tar.gz") as tf:
        tf.extractall(out, filter="data")
    pkg = out / "McRogueFace-0.0.0-test-Linux"

    problems = ln.notice_problems(pkg, "linux")
    check(not problems, "LICENSE.md and THIRD_PARTY_LICENSES.md at the root, identical to the "
          "tree's%s" % "".join("\n    " + p for p in problems))
    libs = ln.shipped_libraries(pkg, "linux")
    check(any(f.startswith("lib/Python/lib.linux-") for f in libs) and len(libs) > 20,
          "the extension modules are among the %d libraries checked" % len(libs))
    problems = ln.unlisted(doc, libs, "linux")
    check(not problems, "every shipped library has an entry%s"
          % "".join("\n    " + p for p in problems))

    print("3. the check fails, naming the library, when an entry is missing")
    flac = [f for f in libs if f.startswith("lib/libFLAC.so.")]
    check(len(flac) == 1, "the package ships one libFLAC (%s)" % flac)
    without_row = "\n".join(l for l in doc.splitlines() if "`lib/libFLAC.so.*`" not in l)
    check(without_row != doc, "the doc has a libFLAC row to remove")
    missed = ln.unlisted(without_row, libs, "linux")
    check(len(missed) == 1 and flac and flac[0] in missed[0],
          "without the libFLAC row exactly %s is reported: %s" % (flac, missed))
    without_entry = "\n".join(l for l in doc.splitlines() if not l.startswith("| `flac` |"))
    missed = ln.doc_problems(without_entry)
    check(any("`flac`" in p and "libFLAC" in p for p in missed),
          "without the `flac` summary entry its row is reported: %s" % missed)

print("4. versions follow the engine")
version = ln.summary_entries(doc).get("cpython", "")
engine_py = "%d.%d" % sys.version_info[:2]
check(version.startswith(engine_py + "."), "the summary's CPython %s is this engine's Python %s"
      % (version, engine_py))
cpython_license = ROOT / "modules" / "cpython" / "LICENSE"
if cpython_license.is_file() and cpython_license.stat().st_size:
    block = "\n".join(("    " + l).rstrip() if l.strip() else ""
                      for l in cpython_license.read_text(encoding="utf-8").strip("\n").splitlines())
    check(block in doc, "modules/cpython/LICENSE is reproduced unchanged")
else:
    print("  note: modules/cpython is not checked out here; its LICENSE is not compared")

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
