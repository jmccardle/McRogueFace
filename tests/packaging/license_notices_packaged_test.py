"""Every package carries the license notices, and THIRD_PARTY_LICENSES.md covers what it ships.

Packages used to ship no license file at all, and THIRD_PARTY_LICENSES.md (then part of
LICENSE.md) named libtcod 1.23.1, SFML 2.5.1 and Python 3.11.1, none of which shipped any more,
and nothing for the bundled libFLAC, the Windows DLLs or the web build.

  1. THIRD_PARTY_LICENSES.md is consistent: every shipped-libraries row names a summary entry,
     and every entry has its section
  2. a real Linux package (mcrf_project package-engine) has LICENSE.md and
     THIRD_PARTY_LICENSES.md at its root, byte-identical to this tree's, and every shared
     library in it (lib/, extension modules included) is covered by a shipped-libraries row
  3. the gate has teeth: with the libtcod row removed the check names lib/libtcod.so.2 (every
     backend's package ships libtcod), and with the `libtcod` summary entry removed it names
     that entry
  4. assets (#717): the package's assets/ is exactly cmake/engine_assets.txt, every file in it
     has a row in the shipped-assets table, and the gate has teeth: a stray file added to the
     unpacked package is named, a removed row is named, a web loader's preload manifest is
     read the same way, and package-engine refuses a build whose assets/ is not the list

The Windows package is checked by license_notices_windows_test.py, the web zip by
web_package_test.py; tools/smoke_package.py runs the same check on every release artifact.
  5. the summary's CPython version is the engine's, and CPython's own LICENSE (when the
     modules/cpython submodule is checked out) is reproduced unchanged
"""
import shutil
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

from _builds import ENGINE, ROOT  # the build under test (#731)
sys.path.insert(0, str(ROOT / "tools"))
import license_notices as ln  # noqa: E402
from mcrf_project.errors import ProjectError  # noqa: E402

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
    tcod = [f for f in libs if f.startswith("lib/libtcod.so.")]
    check(len(tcod) == 1, "the package ships one libtcod (%s)" % tcod)
    without_row = "\n".join(l for l in doc.splitlines() if "`lib/libtcod.so.*`" not in l)
    check(without_row != doc, "the doc has a libtcod row to remove")
    missed = ln.unlisted(without_row, libs, "linux")
    check(len(missed) == 1 and tcod and tcod[0] in missed[0],
          "without the libtcod row exactly %s is reported: %s" % (tcod, missed))
    without_entry = "\n".join(l for l in doc.splitlines() if not l.startswith("| `libtcod` |"))
    missed = ln.doc_problems(without_entry)
    check(any("`libtcod`" in p and "libtcod.so" in p for p in missed),
          "without the `libtcod` summary entry its row is reported: %s" % missed)

    print("4. every shipped asset is listed and licensed")
    from mcrf_project import runtime
    listed = sorted("assets/" + n for n in runtime.engine_assets(ROOT))
    assets = ln.shipped_assets(pkg, "linux")
    check(assets == listed, "the package's assets/ is exactly cmake/engine_assets.txt: %s" % assets)
    problems = ln.asset_problems(pkg, "linux", doc)
    check(not problems, "every shipped asset has a row%s" % "".join("\n    " + p for p in problems))
    check(ln.check_package(pkg, "linux") == [], "check_package passes the real package")
    (pkg / "assets" / "models" / "Stray.glb").write_bytes(b"glTF")
    missed = ln.check_package(pkg, "linux")
    check(len(missed) == 1 and "assets/models/Stray.glb" in missed[0],
          "a stray asset in the package is reported, and only it: %s" % missed)
    (pkg / "assets" / "models" / "Stray.glb").unlink()
    without_row = "\n".join(l for l in doc.splitlines() if "| `assets/sfx/splat1.ogg` |" not in l)
    missed = ln.asset_problems(pkg, "linux", without_row)
    check(len(missed) == 1 and "assets/sfx/splat1.ogg" in missed[0],
          "without the splat1.ogg row exactly it is reported: %s" % missed)
    without_entry = "\n".join(l for l in doc.splitlines() if not l.startswith("| `splat-sound` |"))
    check(any("`splat-sound`" in p and "splat1.ogg" in p for p in ln.doc_problems(without_entry)),
          "without the `splat-sound` summary entry its row is reported")
    shutil.rmtree(pkg / "assets")
    check(any("no assets" in p for p in ln.asset_problems(pkg, "linux", doc)),
          "a package with no assets at all is a failure, not a vacuous pass")

    # The web package's assets are inside mcrogueface.data; its loader names them.
    web = Path(tmp) / "web"
    web.mkdir()
    manifest = ",".join('{filename:"/%s",start:0,end:1}' % n
                        for n in listed + ["lib/python3.15/os.py", "scripts/game.py"])
    (web / "mcrogueface.js").write_text("x;loadPackage({files:[%s],remote_package_size:9});y" % manifest)
    check(ln.shipped_assets(web, "web") == listed and not ln.asset_problems(web, "web", doc),
          "a web loader's preload manifest lists the assets, and they pass")
    (web / "mcrogueface.js").write_text(
        'loadPackage({"files": [{"filename": "/assets/models/Duck.glb", "start": 0, "end": 1}]})')
    missed = ln.asset_problems(web, "web", doc)
    check(len(missed) == 1 and "assets/models/Duck.glb" in missed[0],
          "an unlisted preloaded asset is reported: %s" % missed)
    (web / "mcrogueface.js").write_text("js")
    check(any("cannot be listed" in p for p in ln.asset_problems(web, "web", doc)),
          "a loader with no manifest is a failure, not a vacuous pass")

    # package-engine itself refuses a build whose assets/ is not the list. Stand-in builds:
    # check_engine_assets reads only .dir and .source_root. The build writes the list it
    # copied beside the binary (engine_assets.txt), so the comparison runs with or without a
    # source tree around the build directory, and a directory without it is refused.
    check((ENGINE.parent / runtime.BUILD_ASSETS_MANIFEST).is_file()
          and runtime.parse_asset_list(ENGINE.parent / runtime.BUILD_ASSETS_MANIFEST)
          == runtime.engine_assets(ROOT),
          "the real build wrote %s, equal to the source list" % runtime.BUILD_ASSETS_MANIFEST)

    def refused(build):
        try:
            runtime.check_engine_assets(build)
            return None
        except ProjectError as exc:
            return str(exc)

    def stand_in(name, with_source):
        class Build:
            source_root = (Path(tmp) / name) if with_source else None
            dir = Path(tmp) / name / ("build" if with_source else "elsewhere/deep/build")
        if with_source:
            (Build.source_root / "cmake").mkdir(parents=True)
            shutil.copy(ROOT / runtime.ENGINE_ASSETS_LIST, Build.source_root / runtime.ENGINE_ASSETS_LIST)
        for asset in runtime.engine_assets(ROOT):
            (Build.dir / "assets" / asset).parent.mkdir(parents=True, exist_ok=True)
            (Build.dir / "assets" / asset).write_bytes(b"x")
        shutil.copy(ENGINE.parent / runtime.BUILD_ASSETS_MANIFEST, Build.dir / runtime.BUILD_ASSETS_MANIFEST)
        return Build

    for with_source in (True, False):
        kind = "in a source tree" if with_source else "with no source tree around it"
        Build = stand_in("tree" if with_source else "lone", with_source)
        check(refused(Build) is None, "a build %s holding exactly the list is accepted" % kind)
        (Build.dir / "assets" / "kenney_ice.png").write_bytes(b"x")
        msg = refused(Build)
        check(msg is not None and "not in cmake/engine_assets.txt: assets/kenney_ice.png" in msg,
              "a build %s: a stray file is refused, naming it" % kind)
        (Build.dir / "assets" / "kenney_ice.png").unlink()
        (Build.dir / "assets" / "sfx" / "splat1.ogg").unlink()
        msg = refused(Build)
        check(msg is not None and "not built: assets/sfx/splat1.ogg" in msg,
              "a build %s: a missing file is refused, naming it" % kind)
        (Build.dir / "assets" / "sfx" / "splat1.ogg").write_bytes(b"x")
        (Build.dir / runtime.BUILD_ASSETS_MANIFEST).unlink()
        msg = refused(Build)
        check(msg is not None and runtime.BUILD_ASSETS_MANIFEST in msg and "rebuild" in msg,
              "a build %s without %s is refused, not passed unchecked" % (kind, runtime.BUILD_ASSETS_MANIFEST))
    # a build older than an edit to the source list
    Build = stand_in("stale", True)
    with open(Build.source_root / runtime.ENGINE_ASSETS_LIST, "a") as f:
        f.write("models/new.glb\n")
    msg = refused(Build)
    check(msg is not None and "different list" in msg and "models/new.glb" in msg,
          "a build made before the source list changed is refused")

print("5. versions follow the engine")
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
