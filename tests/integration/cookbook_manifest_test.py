"""#720: the cookbook launcher's recipes are the docs snippets, by construction.

src/scripts/cookbook/manifest.txt is the one list. This checks it against the source tree
and against the build this engine runs from:

* every recipe it names is tests/snippets/<name>.py, stamped status=ok;
* the build's scripts/cookbook/recipes/ holds exactly those files, byte for byte, and the
  source tree has no recipes/ directory (a second copy to drift);
* every demo it names is in src/scripts/cookbook/demos/, and nothing else is there;
* the build's manifest is the source's;
* the parser refuses what the menu could not show, instead of dropping it.
"""
import os
import re
import sys
from pathlib import Path

from cookbook import launcher as cookbook

REPO = Path(__file__).resolve().parents[2]
SOURCE = REPO / "src" / "scripts" / "cookbook"
SNIPPETS = REPO / "tests" / "snippets"
BUILT = Path(cookbook.__file__).resolve().parent

failures = []


def check(ok, message):
    if not ok:
        failures.append(message)
        print("FAIL: " + message)
    return ok


check(BUILT != SOURCE, "the engine imported cookbook from the source tree, not from a build")
manifest = (SOURCE / "manifest.txt").read_text(encoding="utf-8")
check((BUILT / "manifest.txt").read_text(encoding="utf-8") == manifest,
      "the build's manifest.txt is not the source's: rebuild")

entries = cookbook.parse_manifest(manifest, "manifest.txt")
recipes = [e.name for e in entries if e.kind == "recipe"]
demos = [e.name for e in entries if e.kind == "demo"]
check(len(recipes) >= 24, "only %d recipes" % len(recipes))
check(len(demos) >= 1, "no demos")
check(len(set(recipes)) == len(recipes) and len(set(demos)) == len(demos), "an entry is listed twice")

# ---- recipes: the snippet, and only the snippet --------------------------------------
STAMP = re.compile(r"^# mcrf: .*\bstatus=(\w+)")
for name in recipes:
    snippet = SNIPPETS / (name + ".py")
    if not check(snippet.is_file(), "recipe %s: tests/snippets/%s.py does not exist" % (name, name)):
        continue
    first = snippet.read_text(encoding="utf-8").split("\n", 1)[0]
    stamp = STAMP.match(first)
    check(stamp is not None and stamp.group(1) == "ok",
          "recipe %s: the snippet is not stamped status=ok (%r)" % (name, first))
    built = BUILT / "recipes" / (name + ".py")
    if check(built.is_file(), "recipe %s is not in the build's scripts/cookbook/recipes" % name):
        check(built.read_bytes() == snippet.read_bytes(),
              "recipe %s: the build's copy differs from tests/snippets" % name)

in_build = sorted(p.name for p in (BUILT / "recipes").iterdir() if p.name != "__pycache__")
check(in_build == sorted(n + ".py" for n in recipes),
      "scripts/cookbook/recipes holds %d files, the manifest lists %d recipes: %s"
      % (len(in_build), len(recipes),
         sorted(set(in_build) ^ set(n + ".py" for n in recipes))))
check(not (SOURCE / "recipes").exists(),
      "src/scripts/cookbook/recipes exists: recipes are copied from tests/snippets by the build")

# ---- demos ---------------------------------------------------------------------------
for where, root in (("src/scripts", SOURCE), ("the build's scripts", BUILT)):
    present = sorted(p.stem for p in (root / "demos").glob("*.py"))
    check(present == sorted(demos),
          "%s/cookbook/demos and the manifest's demos differ: %s"
          % (where, sorted(set(present) ^ set(demos))))

# Every entry the launcher would show has its file.
for entry in cookbook.load_manifest():
    check(os.path.isfile(entry.path), "%s %s: no file at %s" % (entry.kind, entry.name, entry.path))

# ---- the parser fails early ------------------------------------------------------------
GOOD = "recipe | A | One | 001_x\n"
check(len(cookbook.parse_manifest("# comment\n\n" + GOOD, "t")) == 1, "a good manifest did not parse")
BAD = {
    "an unknown kind": "snippet | A | One | 001_x\n",
    "three fields": "recipe | A | 001_x\n",
    "five fields": "recipe | A | One | 001_x | extra\n",
    "an empty title": "recipe | A |  | 001_x\n",
    "an empty category": "recipe |  | One | 001_x\n",
    "a path as a name": "recipe | A | One | ../001_x\n",
    "a name with .py": "recipe | A | One | 001_x.py\n",
    "a duplicate": GOOD + GOOD,
    "no entries": "# nothing\n",
    "too many entries in a category":
        "".join("recipe | A | T%d | n%d\n" % (i, i) for i in range(cookbook.MAX_ROWS + 1)),
    "too many categories":
        "".join("recipe | C%d | T | n%d\n" % (i, i) for i in range(cookbook.MAX_ROWS + 1)),
}
for what, text in BAD.items():
    try:
        cookbook.parse_manifest(text, "t")
    except cookbook.ManifestError:
        continue
    check(False, "parse_manifest accepted a manifest with " + what)

try:
    cookbook.load_manifest(os.path.join(os.path.dirname(BUILT), "no_such_manifest.txt"))
    check(False, "load_manifest returned for a missing file")
except FileNotFoundError:
    pass

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("PASS: %d recipes, %d demos" % (len(recipes), len(demos)))
sys.exit(0)
