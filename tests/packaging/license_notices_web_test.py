"""The web package carries the license notices, and THIRD_PARTY_LICENSES.md covers what its .wasm links.

The web twin of license_notices_packaged_test.py and license_notices_windows_test.py (#731). A
web package is one .wasm that keeps no names of what it was linked from, so what it contains
is read from the build it is made from: the linker's map (mcrogueface.linkmap, written by
every web build) names every library member, object, Emscripten port and system library that
went into it. The web build is MCRF_WEB_BUILD_DIR (build-wasm-game/, or build-wasm-game-sdl3/
for the SDL3 backend); it is packaged with the engine under test, as `make package-web` and
`make package-web-sdl3` do:

  1. the web build has the running engine's backend (both from their CMake caches, #773)
  2. `mcrf_project package-web` makes a flat zip whose notices and assets pass the package
     check (tools/license_notices.py, the check smoke_package.py runs on the release zip)
  3. every input of the .wasm outside the engine's own objects is covered by a Web row
     (license_notices.py web-build, which the package-web targets run first); for SDL3, SDL 3,
     SDL_mixer 3 and the decoders compiled into it are among them, and no SDL2 port is
  4. the gate has teeth: removing any Web row that covers part of this build makes the check
     name what that row covered; removing an entry from the summary names its rows; a build
     without its map is a failure, never a vacuous pass

Needs a game-shell web build; the runner reports SKIP without one (EXTERNAL_INPUTS).
"""
import fnmatch
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

from _builds import ENGINE, ROOT, WEB_DIR  # the builds under test (#731)
sys.path.insert(0, str(ROOT / "tools"))
import license_notices as ln  # noqa: E402
from mcrf_project import runtime  # noqa: E402

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


if not (WEB_DIR / "mcrogueface.wasm").is_file():
    print("FAIL: %s/mcrogueface.wasm not found; run `make wasm-game` (or `make wasm-game-sdl3`) "
          "from the project root" % WEB_DIR)
    sys.exit(1)

doc = ln.DOC.read_text(encoding="utf-8")
web_backend = runtime.cmake_cache(WEB_DIR).get("MCRF_BACKEND")
engine_backend = runtime.Runtime(ENGINE.parent).backend

print("1. the web build is the engine's backend")
check(web_backend == engine_backend, "%s is the %s backend, as the engine under test (%s)"
      % (WEB_DIR.name, web_backend, engine_backend))

print("2. the package carries the notices, and every asset is listed")
with tempfile.TemporaryDirectory() as tmp:
    out = Path(tmp) / "out"
    r = subprocess.run([str(ENGINE), "-m", "mcrf_project", "package-web", "--build", str(WEB_DIR),
                        "--version", "0.0.0-test", "--out", str(out)],
                       capture_output=True, text=True, timeout=170)
    zpath = out / "McRogueFace-0.0.0-test-WASM.zip"
    check(r.returncode == 0 and zpath.is_file(), "package-web writes %s%s"
          % (zpath.name, "" if r.returncode == 0 else "\n" + r.stdout + r.stderr))
    if zpath.is_file():
        pkg = Path(tmp) / "pkg"
        with zipfile.ZipFile(zpath) as zf:
            names = zf.namelist()
            zf.extractall(pkg)
        check("index.html" in names and not any("/" in n for n in names),
              "a flat zip with index.html at the root: %s" % sorted(names))
        problems = ln.check_package(pkg, "web")
        check(not problems, "the package check passes (notices identical to the tree's, every "
              "preloaded asset listed)%s" % "".join("\n    " + p for p in problems))

print("3. every input of the .wasm has a Web row")
inputs = ln.web_link_inputs(WEB_DIR)
files = sorted(set(inputs.values()))
check(any(f.startswith("libpython3.") for f in files) and "libtcod.a" in files and len(inputs) > 100,
      "the map names CPython and libtcod among %d inputs (%d files)" % (len(inputs), len(files)))
if web_backend == "sdl3":
    mixer = sorted(i for i in inputs if i.startswith("libSDL3_mixer.a("))
    check("libSDL3.a" in files and any("decoder_drflac" in m for m in mixer)
          and any("decoder_drmp3" in m for m in mixer) and any("decoder_stb_vorbis" in m for m in mixer),
          "SDL 3, and SDL_mixer 3 with dr_flac, dr_mp3 and stb_vorbis, are linked: %s" % mixer)
    check(not any(f.startswith(("libSDL2", "libogg", "libvorbis")) for f in files),
          "no SDL2 port, and no libogg/libvorbis, is linked: %s" % files)
problems = ln.web_build_problems(WEB_DIR, doc)
check(not problems, "license_notices.py web-build passes%s" % "".join("\n    " + p for p in problems))

print("4. the gate has teeth")
rows = [l for l in doc.splitlines() if l.startswith("| Web | `")]
toothed = []
for row in rows:
    glob = ln._code(row.split("|")[2].strip())
    covered = sorted(i for i in inputs if fnmatch.fnmatch(i, glob))
    if not covered:
        continue  # the other backend's row (or a library this build does not link)
    missed = ln.web_build_problems(WEB_DIR, doc.replace(row + "\n", ""))
    # One message per file the row covered (an archive's members named in it), and no other.
    named = {m.split()[2] for m in missed if m.startswith("Web links ")}
    expected = {inputs[i] for i in covered}
    if named == expected and len(missed) == len(named):
        toothed.append(glob)
    else:
        check(False, "without the row for %s the check names exactly %s: %s"
              % (glob, sorted(expected), missed))
check(len(toothed) >= 15, "removing any of the %d Web rows that cover this build names what it "
      "covered: %s" % (len(toothed), ", ".join(toothed)))
if web_backend == "sdl3":
    for glob in ("libSDL3.a(*)", "libSDL3_mixer.a(SDL_mixer*.c.o)",
                 "libSDL3_mixer.a(decoder_drflac.c.o)", "libSDL3_mixer.a(decoder_stb_vorbis.c.o)"):
        check(glob in toothed, "the %s row has teeth" % glob)
without_entry = "\n".join(l for l in doc.splitlines() if not l.startswith("| `sdl3` |"))
check(any("`sdl3`" in p and "libSDL3.a" in p for p in ln.web_build_problems(WEB_DIR, without_entry)),
      "without the `sdl3` summary entry its Web row is reported")
with tempfile.TemporaryDirectory() as tmp:
    nomap = ln.web_build_problems(tmp, doc)
    check(len(nomap) == 1 and ln.WEB_LINK_MAP in nomap[0],
          "a build without %s fails, naming it: %s" % (ln.WEB_LINK_MAP, nomap))

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
