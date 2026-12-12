#!/usr/bin/env python3
"""Check a package's license notices against THIRD_PARTY_LICENSES.md.

THIRD_PARTY_LICENSES.md has three machine-readable tables: the summary (one row per entry,
its first column the entry's stable id in backticks), "Shipped libraries" (package,
file glob, entry) and "Shipped assets" (file, entry). A package passes when:

  * it carries the notices runtime.PLATFORM_NOTICES names at its root, LICENSE.md and
    THIRD_PARTY_LICENSES.md byte-identical to this tree's (and on Windows
    PYTHON-LICENSE.txt identical to __lib_windows/LICENSE.txt, when that is here);
  * every shared library it ships (Linux: every real *.so* file under lib/; Windows: every
    *.dll and *.pyd) matches a row of the shipped-libraries table for its platform;
  * every asset it ships (every file under assets/; in the web package, every /assets/ file
    the preload manifest in mcrogueface.js names) has a row in the "Shipped assets" table
    (#717), which names files exactly, with no globs;
  * every entry a row names is in the summary and has its section (<a id="entry">).

Usage:  tools/license_notices.py PACKAGE_DIR {linux,windows,web}
Used by tests/packaging/license_notices_*_test.py and tools/smoke_package.py.
"""
import fnmatch
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "src" / "pylib"))
from mcrf_project.runtime import PLATFORM_NOTICES  # noqa: E402  (the one list of notices)

DOC = ROOT / "THIRD_PARTY_LICENSES.md"
PLATFORM_TITLES = {"linux": "Linux", "windows": "Windows", "web": "Web"}
# Where each shipped notice comes from in this tree (checked when the source is here).
NOTICE_SOURCES = {"LICENSE.md": ROOT / "LICENSE.md",
                  "THIRD_PARTY_LICENSES.md": DOC,
                  "PYTHON-LICENSE.txt": ROOT / "__lib_windows" / "LICENSE.txt"}


def _section(doc, heading):
    """The lines of the `## heading` section."""
    lines = doc.splitlines()
    try:
        start = lines.index("## " + heading)
    except ValueError:
        return []
    end = next((i for i in range(start + 1, len(lines)) if lines[i].startswith("## ")), len(lines))
    return lines[start + 1:end]


def _table_rows(lines):
    rows = []
    for line in lines:
        if line.startswith("|") and not re.match(r"^\|[-| ]+\|$", line):
            rows.append([c.strip() for c in line.strip().strip("|").split("|")])
    return rows[1:]  # without the header


def _code(cell):
    m = re.fullmatch(r"`([^`]+)`", cell)
    return m.group(1) if m else None


def summary_entries(doc):
    """{entry id: version cell} from the summary table."""
    return {_code(r[0]): r[2] for r in _table_rows(_section(doc, "Summary")) if _code(r[0])}


def shipped_rows(doc):
    """[(platform title, glob, entry id)] from the shipped-libraries table."""
    return [(r[0], _code(r[1]), _code(r[2])) for r in _table_rows(_section(doc, "Shipped libraries"))]


def asset_rows(doc):
    """[(file, entry id)] from the shipped-assets table."""
    return [(_code(r[0]), _code(r[1])) for r in _table_rows(_section(doc, "Shipped assets"))
            if len(r) >= 2]


def anchors(doc):
    return set(re.findall(r'<a id="([^"]+)"></a>', doc))


def doc_problems(doc):
    """Inconsistencies inside the document itself."""
    problems = []
    entries, ids = summary_entries(doc), anchors(doc)
    if not entries:
        problems.append("no summary table (## Summary) with `entry` ids")
    for entry in sorted(set(entries) - ids):
        problems.append("summary entry `%s` has no section (<a id=\"%s\"></a>)" % (entry, entry))
    rows = shipped_rows(doc)
    if not rows:
        problems.append("no shipped-libraries table (## Shipped libraries)")
    for platform, glob, entry in rows:
        if platform not in PLATFORM_TITLES.values() or not glob or not entry:
            problems.append("malformed shipped-libraries row: %s | %s | %s" % (platform, glob, entry))
        elif entry not in entries:
            problems.append("shipped-libraries row %s `%s` names `%s`, which is not in the summary"
                            % (platform, glob, entry))
    assets = asset_rows(doc)
    if not assets:
        problems.append("no shipped-assets table (## Shipped assets)")
    for name, entry in assets:
        if not name or not entry or not name.startswith("assets/"):
            problems.append("malformed shipped-assets row: %s | %s" % (name, entry))
        elif entry not in entries:
            problems.append("shipped-assets row `%s` names `%s`, which is not in the summary"
                            % (name, entry))
    return problems


WEB_MANIFEST = "mcrogueface.js"


def shipped_assets(pkg, platform):
    """Every asset file in the unpacked package `pkg`, as paths from its root
    ("assets/..."). Raises ValueError when they cannot be listed."""
    pkg = Path(pkg)
    if platform == "web":
        # Emscripten's file packager writes the preloaded files' names into the loader:
        # loadPackage({files:[{filename:"/assets/x",start:..,end:..}, ...]}).
        js = pkg / WEB_MANIFEST
        if not js.is_file():
            raise ValueError("no %s to read the preloaded file list from" % WEB_MANIFEST)
        names = re.findall(r"""["']?filename["']?\s*:\s*["'](/[^"']+)["']""",
                           js.read_text(encoding="utf-8", errors="replace"))
        if not names:
            raise ValueError("%s names no preloaded files (no loadPackage manifest)" % WEB_MANIFEST)
        return sorted(n.lstrip("/") for n in names if n.startswith("/assets/"))
    return sorted(p.relative_to(pkg).as_posix() for p in (pkg / "assets").rglob("*")
                  if p.is_file() or p.is_symlink())


def unlisted_assets(doc, files, platform):
    """The asset files no shipped-assets row names, each with a message."""
    listed = {name for name, entry in asset_rows(doc)}
    return ["%s ships %s, which has no row in THIRD_PARTY_LICENSES.md's shipped-assets table"
            % (PLATFORM_TITLES[platform], f) for f in files if f not in listed]


def asset_problems(pkg, platform, doc):
    try:
        files = shipped_assets(pkg, platform)
    except ValueError as exc:
        return ["the %s package's assets cannot be listed: %s" % (PLATFORM_TITLES[platform], exc)]
    if not files:
        return ["the %s package ships no assets at all (not even the engine font)"
                % PLATFORM_TITLES[platform]]
    return unlisted_assets(doc, files, platform)


def shipped_libraries(pkg, platform):
    """Every shared library in the unpacked package `pkg`, as paths relative to it."""
    pkg = Path(pkg)
    if platform == "linux":
        found = [p for p in (pkg / "lib").rglob("*")
                 if p.is_file() and not p.is_symlink() and re.search(r"\.so(\.|$)", p.name)]
    elif platform == "windows":
        found = [p for p in pkg.rglob("*") if p.is_file() and p.suffix.lower() in (".dll", ".pyd")]
    else:
        found = []
    return sorted(p.relative_to(pkg).as_posix() for p in found)


def unlisted(doc, files, platform):
    """The files no shipped-libraries row of `platform` covers, each with a message."""
    title = PLATFORM_TITLES[platform]
    globs = [g for p, g, e in shipped_rows(doc) if p == title and g]
    return ["%s ships %s, which no row of THIRD_PARTY_LICENSES.md's shipped-libraries table "
            "covers" % (title, f) for f in files if not any(fnmatch.fnmatch(f, g) for g in globs)]


def notice_problems(pkg, platform):
    problems = []
    for name in PLATFORM_NOTICES[platform]:
        shipped = Path(pkg) / name
        if not shipped.is_file():
            problems.append("the %s package has no %s at its root" % (PLATFORM_TITLES[platform], name))
            continue
        source = NOTICE_SOURCES[name]
        if source.is_file() and shipped.read_bytes() != source.read_bytes():
            problems.append("the %s package's %s differs from %s"
                            % (PLATFORM_TITLES[platform], name, source.relative_to(ROOT)))
    return problems


def check_package(pkg, platform, doc=None):
    """Every problem with the unpacked package `pkg`; [] when it passes."""
    doc = DOC.read_text(encoding="utf-8") if doc is None else doc
    return (doc_problems(doc) + notice_problems(pkg, platform)
            + unlisted(doc, shipped_libraries(pkg, platform), platform)
            + asset_problems(pkg, platform, doc))


def main(argv):
    if len(argv) != 3 or argv[2] not in PLATFORM_TITLES:
        print(__doc__.split("\n\n")[-1].strip().splitlines()[0], file=sys.stderr)
        return 2
    problems = check_package(argv[1], argv[2])
    for p in problems:
        print("FAIL: " + p)
    if not problems:
        print("ok: %s's license notices are complete" % argv[1])
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
