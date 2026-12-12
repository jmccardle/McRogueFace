"""The Windows package carries the license notices, and THIRD_PARTY_LICENSES.md covers its DLLs.

The Windows twin of license_notices_packaged_test.py. Stages build-windows/ with
Runtime.stage() (what `package-engine` and `dist --platform windows` both do) and checks:

  1. LICENSE.md and THIRD_PARTY_LICENSES.md at the root, identical to this tree's, and
     PYTHON-LICENSE.txt, identical to python.org's LICENSE.txt in __lib_windows/
  2. every DLL and .pyd in the staged package is covered by a shipped-libraries row
  3. with the openal32.dll row removed, the check names openal32.dll
  4. build-windows/assets is exactly cmake/engine_assets.txt, every file in it has a
     shipped-assets row, and a stray asset is named (#717)

Needs a `make windows` build; the runner reports SKIP without one (EXTERNAL_INPUTS).
"""
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WIN = ROOT / "build-windows"
sys.path.insert(0, str(ROOT / "tools"))
import license_notices as ln  # noqa: E402
from mcrf_project import runtime  # noqa: E402
from mcrf_project.errors import ProjectError  # noqa: E402
from mcrf_project.runtime import Runtime  # noqa: E402

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


if not (WIN / "mcrogueface.exe").is_file():
    print("FAIL: build-windows/mcrogueface.exe not found; run `make windows` from the project root")
    sys.exit(1)

doc = ln.DOC.read_text(encoding="utf-8")
with tempfile.TemporaryDirectory() as tmp:
    pkg = Path(tmp) / "pkg"
    Runtime(WIN).stage(pkg)

    print("1. the notices are at the root")
    problems = ln.notice_problems(pkg, "windows")
    check(not problems, "LICENSE.md, THIRD_PARTY_LICENSES.md and PYTHON-LICENSE.txt, identical "
          "to their sources%s" % "".join("\n    " + p for p in problems))

    print("2. every DLL and .pyd has an entry")
    libs = ln.shipped_libraries(pkg, "windows")
    check("openal32.dll" in libs and any(f.endswith(".pyd") for f in libs),
          "openal32.dll and the extension modules are among the %d files checked" % len(libs))
    problems = ln.unlisted(doc, libs, "windows")
    check(not problems, "every shipped DLL has an entry%s" % "".join("\n    " + p for p in problems))

    print("3. the check fails, naming the DLL, when an entry is missing")
    without_row = "\n".join(l for l in doc.splitlines() if "| `openal32.dll` |" not in l)
    missed = ln.unlisted(without_row, libs, "windows")
    check(len(missed) == 1 and "openal32.dll" in missed[0],
          "without the openal32.dll row exactly it is reported: %s" % missed)

    print("4. every shipped asset is listed and licensed (#717)")
    engine = Runtime(WIN)
    try:
        runtime.check_engine_assets(engine)
        check(True, "build-windows/assets is exactly cmake/engine_assets.txt")
    except ProjectError as exc:
        check(False, "build-windows/assets is exactly cmake/engine_assets.txt: %s" % exc)
    runtime.copy_content(pkg, WIN / "assets", None)
    problems = ln.asset_problems(pkg, "windows", doc)
    check(not problems, "every shipped asset has a row%s" % "".join("\n    " + p for p in problems))
    (pkg / "assets" / "Stray.png").write_bytes(b"x")
    missed = ln.asset_problems(pkg, "windows", doc)
    check(len(missed) == 1 and "assets/Stray.png" in missed[0],
          "a stray asset in the package is reported: %s" % missed)

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
