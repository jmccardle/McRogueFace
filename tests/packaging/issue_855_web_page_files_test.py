"""#855: a web build is linked again when a file it packs into the page changes.

Scripts, assets and the standard library go into mcrogueface.data at the link (--preload-file).
The link depended on none of them, so an edited game built "successfully" into the old page.
This reads the makefile CMake wrote for the web build (MCRF_WEB_BUILD_DIR, build-wasm-game/ by
default), so it builds nothing: every file the page is made of, and the list of them (which
changes when one is added or removed), must be a prerequisite of the page.

Needs a web build; the runner reports SKIP without one (EXTERNAL_INPUTS).
"""
import sys

from _builds import ROOT, WEB_DIR
from mcrf_project import runtime

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


rules = WEB_DIR / "CMakeFiles" / "mcrogueface.dir" / "build.make"
prerequisites = set()
for line in rules.read_text(encoding="utf-8").splitlines():
    target, colon, path = line.partition(": ")
    if colon and target == "mcrogueface.html":
        # relative to the build directory, or absolute; make escapes a space
        prerequisites.add((WEB_DIR / path.strip().replace("\\ ", " ")).resolve())

scripts = [p for p in (ROOT / "src" / "scripts").rglob("*") if p.is_file() and "__pycache__" not in p.parts]
stdlib = [p for p in (ROOT / "wasm_stdlib" / "lib").rglob("*") if p.is_file() and "__pycache__" not in p.parts]
recipes = [ROOT / "tests" / "snippets" / (line.split("|")[3].strip() + ".py")
           for line in (ROOT / "src/scripts/cookbook/manifest.txt").read_text(encoding="utf-8").splitlines()
           if line.startswith("recipe")]
assets = [ROOT / "assets" / name for name in runtime.parse_asset_list(ROOT / "cmake" / "engine_assets.txt")]
for what, files in (("script", scripts), ("standard library file", stdlib), ("cookbook recipe", recipes),
                    ("asset", assets), ("page template", [ROOT / "src" / "shell_game.html"]),
                    ("list of the page's files", [WEB_DIR / "page_files.txt"])):
    missing = [str(p) for p in files if p.resolve() not in prerequisites]
    check(files and not missing, "the page is linked again when a %s changes (%d)%s"
          % (what, len(files), ": not " + ", ".join(missing[:5]) if missing else ""))

print("FAIL" if failures else "PASS")
sys.exit(1 if failures else 0)
