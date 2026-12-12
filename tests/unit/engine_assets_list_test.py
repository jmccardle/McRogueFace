"""One list of engine assets: cmake/engine_assets.txt (#717).

assets/ used to be gitignored and copied whole into every build, web preload and package, so
a package held whatever was lying in a developer's assets/ directory (about 30 untracked
files, several under licences that need attribution), and tests that needed those files
skipped everywhere else. Now:

  1. the list equals the tracked files (`git ls-files assets`); in a source tree without
     git, the files on disk
  2. the build's assets/ holds exactly the listed files, byte-identical to the tree's
  3. every listed file has a row in THIRD_PARTY_LICENSES.md's shipped-assets table, and
     the table names nothing that is not listed
  4. assets/ is not gitignored, CMake copies no whole assets directory, and the engine's
     web preload is per listed file
  5. a new game project's default assets are all in the list
  6. the runner's skip table (EXTERNAL_INPUTS) has no engine-asset entry: a test that needs
     an engine asset fails without it, in CI as anywhere
"""
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import license_notices as ln  # noqa: E402
from mcrf_project import project, runtime  # noqa: E402

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


listed = runtime.engine_assets(ROOT)
check(len(listed) == len(set(listed)) and listed, "the list has %d entries, none twice" % len(listed))

print("1. the list is the tracked asset set")
if (ROOT / ".git").exists():
    r = subprocess.run(["git", "-C", str(ROOT), "ls-files", "-z", "assets"],
                       capture_output=True, text=True, timeout=30)
    check(r.returncode == 0, "git ls-files assets runs%s" % ("" if r.returncode == 0 else ": " + r.stderr))
    tracked = sorted(n[len("assets/"):] for n in r.stdout.split("\0") if n)
    check(tracked == sorted(listed),
          "git ls-files assets == cmake/engine_assets.txt (only tracked: %s; only listed: %s)"
          % (sorted(set(tracked) - set(listed)), sorted(set(listed) - set(tracked))))
else:
    on_disk = sorted(p.relative_to(ROOT / "assets").as_posix()
                     for p in (ROOT / "assets").rglob("*") if p.is_file())
    print("  note: not a git checkout; comparing the list with the files in assets/")
    check(on_disk == sorted(listed), "assets/ on disk == cmake/engine_assets.txt: %s" % on_disk)

print("2. the build's assets/ is exactly the list")
build_assets = Path("assets").resolve()       # the cwd is the build (or a worker's link to it)
have = sorted(p.relative_to(build_assets).as_posix() for p in build_assets.rglob("*") if p.is_file())
check(have == sorted(listed), "build assets/ == the list: %s" % have)
for name in listed:
    check((build_assets / name).is_file()
          and (build_assets / name).read_bytes() == (ROOT / "assets" / name).read_bytes(),
          "assets/%s is the tree's file" % name)

print("3. every listed asset has a license row, and only those")
doc = ln.DOC.read_text(encoding="utf-8")
rows = sorted(name for name, entry in ln.asset_rows(doc))
check(rows == sorted("assets/" + n for n in listed),
      "THIRD_PARTY_LICENSES.md's shipped-assets table == the list: %s" % rows)
check(not ln.doc_problems(doc), "the table's entries are in the summary")

print("4. nothing copies or ignores the whole directory")
gitignore = (ROOT / ".gitignore").read_text(encoding="utf-8").splitlines()
check(not any(re.fullmatch(r"/?assets/?\*{0,2}", l.strip()) for l in gitignore),
      ".gitignore does not ignore assets/")
cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
check(not re.search(r"copy_directory\s+\$\{CMAKE_SOURCE_DIR\}/assets\b", cmake),
      "CMakeLists.txt has no copy_directory of assets/")
check("include(${CMAKE_SOURCE_DIR}/cmake/EngineAssets.cmake)" in cmake
      and cmake.count("mcrf_engine_assets_commands(") == 2,
      "the build and the fuzz harness both copy from the list")
check("--preload-file=${MCRF_ASSETS_DIR}@/assets" in cmake
      and "--preload-file=${CMAKE_SOURCE_DIR}/assets/${_asset}@/assets/${_asset}" in cmake,
      "web: the engine preloads listed files; a game's MCRF_ASSETS_DIR is preloaded whole")

print("5. a new project's default assets are engine assets")
check(set(project.DEFAULT_ASSETS) <= set(listed),
      "mcrf_project init copies %s, all listed" % (project.DEFAULT_ASSETS,))

print("6. no test may skip for a missing engine asset")
sys.path.insert(0, str(ROOT / "tests"))
import run_tests  # noqa: E402
PAID_PACK = "unit/shade_sprite_factions_pack_test.py"
asset_skips = sorted(key for key, (paths, reason) in run_tests.EXTERNAL_INPUTS.items()
                     if key != PAID_PACK
                     and any(str(q).startswith("assets/") for p in paths
                             for q in (p if isinstance(p, tuple) else (p,))))
check(not asset_skips, "tests/run_tests.py EXTERNAL_INPUTS names nothing under assets/ (apart "
      "from the paid pack of %s): %s" % (PAID_PACK, asset_skips))
check(PAID_PACK in run_tests.EXTERNAL_INPUTS, "the paid pack's test is an explicit entry")

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
