#!/usr/bin/env python3
"""Smoke-test release packages the way a user gets them (#475).

Each archive is unpacked into a fresh directory outside the source tree and run from
there, so nothing resolves against the build tree:

  *-Linux.tar.gz     ./mcrogueface; then, in clean Debian 13 and Ubuntu 24.04
                     containers with only the documented packages installed (ENGINE_PACKAGES
                     for the package's backend, and STDLIB_PACKAGES), the same checks run
                     directly (no run.sh, no LD_LIBRARY_PATH), `ldd` finding every dependency
                     of every ELF in the package (#525), a sound playing on the container's
                     audio driver, and every library the engine loaded at run time, dlopen
                     included (SDL opens its window-system and audio libraries by name, #731),
                     coming from a documented package (needs podman or docker,
                     --no-clean-distro skips it)
  *-Windows.zip      wine mcrogueface.exe   (needs wine)
  *-WASM.zip         index.html at the zip root, then tests/wasm/run_wasm_tests.py in
                     headless Chromium (needs the .venv-wasmtest Playwright venv); its
                     first check is that the page's default game.py boots and runs frames

Every package must first boot its own default game (#704): the binary is started with no
script argument, windowed, so it runs scripts/game.py as a player's double-click does.
On the desktop that run is `--screenshot` (#584): it exits 1 if game.py raised (#581),
so it must exit 0, write the image and print no error. (It draws the scene game.py set up
but runs no frame; the web check does run frames.) Desktop runs need an X display
(xvfb-run; CI and tools/release.sh provide one).

The default game is the cookbook launcher (#720), so a desktop package must then start
every entry of its own menu, from its own files: the launcher is started headless, as
game.py starts it, and each entry of the package's scripts/cookbook/manifest.txt is
launched, run for a few frames and left again. The package's scripts/cookbook/recipes
must hold exactly the manifest's recipes. (The suite drives the same launcher from the
build tree, with input and screenshots: tests/integration/cookbook_launcher_test.py.)

Then desktop packages must report the expected mcrfpy.__version__, run Python 3.15, import
the networking/async stdlib the package promises (ssl, socket, asyncio, selectors,
sqlite3), venv and ensurepip (#505) and compute FOV with the shipped libtcod. Exit 0 only if every package passes.

    tools/smoke_package.py --version 0.3.1 dist/McRogueFace-0.3.1-*
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import license_notices  # noqa: E402
from mcrf_project import runtime  # noqa: E402  (license_notices put src/pylib on sys.path)
WASM_VENV_PY = ROOT / ".venv-wasmtest" / "bin" / "python"

# The Linux floor (#525): Debian 13 / Ubuntu 24.04 and newer (glibc >= 2.38). Every image
# is a clean install plus exactly these packages, which README.md documents: the first list
# is what the engine needs to start, per backend (the package's backend is read from the
# libraries its binary links), the second what some stdlib modules need (the Python
# extension modules under lib/Python/). The package ships everything else: its
# DT_NEEDED closure (runtime.py), libFLAC included for SFML.
#
# SFML links its host libraries, so `ldd` proves its list. SDL3 links only libX11 and FreeType
# and opens the rest with dlopen (X11 extensions, GL, ALSA), and runs without one it cannot
# open (no cursors without Xcursor, say): the container run requires REQUIRED_LOADS, the
# libraries of the drivers and features tools/sdl3_common.sh asserts SDL was built with, to
# be loaded, and every library loaded to come from a documented package. libgl1 brings Mesa's
# GLX driver on both distros.
CLEAN_DISTRO_IMAGES = ("docker.io/library/debian:13-slim", "docker.io/library/ubuntu:24.04")
ENGINE_PACKAGES = {
    "sfml": ("libopenal1 libvorbisfile3 libvorbisenc2 libfreetype6 libx11-6 libxrandr2 "
             "libxcursor1 libudev1 libopengl0 libgl1"),
    "sdl3": ("libx11-6 libxext6 libxcursor1 libxi6 libxfixes3 libxrandr2 libgl1 libfreetype6 "
             "libasound2t64"),
}
STDLIB_PACKAGES = ("libsqlite3-0 libssl3t64 libffi8 libreadline8t64 libgdbm6t64 libncursesw6 "
                   "libuuid1 libbz2-1.0 liblzma5 libzstd1")
REQUIRED_LOADS = {
    "sfml": (),
    "sdl3": ("libX11.so.6", "libXext.so.6", "libXcursor.so.1", "libXi.so.6", "libXfixes.so.3",
             "libXrandr.so.2", "libGL.so.1", "libasound.so.2"),
}
# Recommended, documented in README.md beside ENGINE_PACKAGES: the sound servers' client
# libraries (SDL plays through PipeWire or PulseAudio when one runs, else ALSA) and native
# Wayland (with EGL). The gate installs them after the checks above (so they are not needed to
# pass them) and requires the audio libraries among them to load: RECOMMENDED_LOADS, the
# libraries SDL opens for its PipeWire and PulseAudio drivers.
RECOMMENDED_PACKAGES = {
    "sfml": "",
    "sdl3": ("libpipewire-0.3-0t64 libpulse0 libwayland-client0 libwayland-cursor0 "
             "libwayland-egl1 libxkbcommon0 libdecor-0-0 libegl1"),
}
RECOMMENDED_LOADS = {"sfml": (), "sdl3": ("libpipewire-0.3.so.0", "libpulse.so.0")}
# The audio device in the container, which has no sound card or server: OpenAL's null backend
# for SFML; for SDL3 its real ALSA driver on ALSA's null PCM (sound is consumed and dropped),
# so libasound is loaded and a device opens, as on a machine with a card.
CONTAINER_AUDIO = {
    "sfml": ("ALSOFT_DRIVERS=null", ""),
    "sdl3": ("", "printf 'pcm.!default { type null }\\n' > /root/.asoundrc"),
}
# Test-only, installed after the dependency check: the probe builds a Grid, which needs a
# display (#451), so it runs under Xvfb. (A library one of these brings is not documented:
# if the engine loads it, the undocumented-library check names it.)
TEST_PACKAGES = "xvfb libgl1-mesa-dri"
CONTAINER_TOOLS = ("podman", "docker")

# Runs inside the container, in the unpacked package (mounted read-only at /pkg). The
# documented packages are installed first and alone, so the ldd check proves they suffice;
# the packages that install records are the documented set the run-time check compares with.
# Every engine run records the libraries the dynamic loader initialised (LD_DEBUG=files: the
# DT_NEEDED ones and every dlopen), and each one outside the package must belong to one of them.
CLEAN_DISTRO_SCRIPT = """set -e
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq >/dev/null || {{ echo "APT-FAILED update"; exit 5; }}
apt-get install -y -qq --no-install-recommends {packages} >/dev/null \\
    || {{ echo "APT-FAILED install of the documented packages"; exit 5; }}
dpkg-query -W -f '${{Package}}\\n' | sort > /tmp/documented.txt
cd /pkg
missing=$(for f in mcrogueface $(find lib -type f \\( -name '*.so' -o -name '*.so.*' \\)); do ldd "$f" 2>&1 | grep 'not found' | sed "s|^|$f: |"; done)
if [ -n "$missing" ]; then echo "DEPS-NOT-FOUND"; echo "$missing"; exit 3; fi
echo "DEPS-OK"
apt-get install -y -qq --no-install-recommends {test_packages} >/dev/null \\
    || {{ echo "APT-FAILED install of the test-only packages"; exit 5; }}
{audio_setup}
Xvfb :99 -nolisten tcp >/dev/null 2>&1 &
for i in $(seq 100); do [ -e /tmp/.X11-unix/X99 ] && break; sleep 0.1; done
[ -e /tmp/.X11-unix/X99 ] || {{ echo "XVFB-FAILED"; exit 4; }}
run() {{ tag=$1; shift; env DISPLAY=:99 {audio_env} LD_DEBUG=files LD_DEBUG_OUTPUT=/tmp/ld-$tag timeout 120 ./mcrogueface "$@"; }}
loaded() {{ cat /tmp/ld-$1.* 2>/dev/null | grep -oE 'calling init: [^ ]+' | sed 's/calling init: //' | sort -u; }}
echo "BOOT-BEGIN"
brc=0
run boot --screenshot /tmp/{shot} 2>&1 || brc=$?
shot=no; [ -s /tmp/{shot} ] && shot=yes
echo "BOOT-END $brc $shot"
echo "AUDIO-BEGIN"
arc=0
run audio --headless --audio-on -c "$AUDIO_PROBE" 2>&1 || arc=$?
echo "AUDIO-END $arc"
rc=0
run probe --headless -c "$PROBE" || rc=$?
for lib in $(loaded boot; loaded audio; loaded probe); do
    case "$lib" in /pkg/*) continue ;; esac
    owner=$(dpkg -S "$(readlink -f "$lib")" 2>/dev/null || dpkg -S "$lib" 2>/dev/null || true)
    owner=${{owner%%:*}}
    grep -qx "${{owner:-none}}" /tmp/documented.txt || echo "UNDOCUMENTED-LIB ${{owner:-no package}} $lib"
    echo "LOADED $(basename "$lib")"
done | sort -u
if [ -n "{recommended}" ]; then
    apt-get install -y -qq --no-install-recommends {recommended} >/dev/null \\
        || {{ echo "APT-FAILED install of the recommended packages"; exit 5; }}
    run recommended --headless --audio-on -c "$AUDIO_PROBE" >/dev/null 2>&1 || true
    for lib in $(loaded recommended); do echo "RECOMMENDED-LOADED $(basename "$lib")"; done
fi
kill %1 2>/dev/null || true
exit $rc
"""

# A sound from the package's own assets (a stb_vorbis / libvorbis decode), played on the
# device: no "no audio device" warning, and playing once started.
AUDIO_PROBE = (
    "import mcrfpy, sys\n"
    "s = mcrfpy.Sound('assets/sfx/splat1.ogg')\n"
    "s.play()\n"
    "print('AUDIO', s.playing, round(s.duration, 2))\n"
    "sys.exit(0)\n"
)
NO_AUDIO_DEVICE = "has no audio device"

PROBE = (
    "import mcrfpy, sys, ssl, socket, asyncio, selectors, sqlite3, pydoc, sysconfig, venv, ensurepip\n"
    "import hashlib, _hashlib\n"
    "sysconfig.get_path('stdlib')\n"
    # _ssl/_hashlib use the host's libssl3 (not shipped): they must load on the oldest
    # supported OpenSSL (Ubuntu 24.04's 3.0), and work, not only import
    "ssl.create_default_context(); hashlib.sha3_256(b'x').hexdigest()\n"
    "g = mcrfpy.Grid(grid_size=(10, 10))\n"
    "g.compute_fov((5, 5), radius=4)\n"
    "print('SMOKE', mcrfpy.__version__, sys.version.split()[0], sys.platform)\n"
    "sys.exit(0)\n"
)


def fail(msg):
    raise SystemExit("smoke_package: FAIL: " + msg)


def only_dir(path):
    entries = list(Path(path).iterdir())
    if len(entries) != 1 or not entries[0].is_dir():
        fail("%s should unpack to one top-level folder, got %s"
             % (path, sorted(e.name for e in entries)))
    return entries[0]


def check_probe(label, out, rc, version):
    line = next((l for l in out.splitlines() if l.startswith("SMOKE ")), None)
    if rc != 0 or line is None:
        fail("%s: probe exited %d without its SMOKE line:\n%s" % (label, rc, out[-1500:]))
    _, got, py, plat = line.split()
    if got != version:
        fail("%s: mcrfpy.__version__ is %s, expected %s" % (label, got, version))
    if not py.startswith("3.15"):
        fail("%s: ships Python %s, expected 3.15" % (label, py))
    print("  ok: %s: McRogueFace %s, Python %s, %s; ssl/hashlib/socket/asyncio/selectors/sqlite3/venv/ensurepip "
          "import, TLS context, FOV runs" % (label, got, py, plat))


# The default-game boot (#704): `mcrogueface --screenshot SHOT` with no script argument runs
# scripts/game.py, draws the scene it set up, saves SHOT and exits 0; a game.py that raised
# has failed the run (#581), so it exits 1 and writes nothing.
SHOT = "smoke-default-game.png"
# An error the engine or Python printed: a traceback, the last line of an exception (a
# SyntaxError has no "Traceback" line), or an engine error ("mcrogueface: can't open file").
BOOT_ERROR = re.compile(r"^(Traceback \(most recent call last\):"
                        r"|mcrogueface: "
                        r"|([A-Za-z_][\w.]*\.)?[A-Za-z_]\w*(Error|Exception)(: |$))")
ANSI_ESCAPE = re.compile(r"\x1b\[[0-9;]*m")   # a coloured traceback (PYTHON_COLORS, FORCE_COLOR)


# The cookbook launcher, from the package (#720): every entry of the package's own menu
# starts, runs frames and is left again. Printed last: "COOKBOOK <entries> <recipes>".
COOKBOOK_FRAMES = 5
COOKBOOK_PROBE = (
    "import os, sys, mcrfpy\n"
    "from cookbook import launcher as cookbook\n"
    "def fail(message):\n"
    "    print('COOKBOOK-FAIL ' + message)\n"
    "    sys.exit(1)\n"
    "app = cookbook.main()\n"
    "mcrfpy.step(0.016)\n"
    "recipes = sorted(e.name + '.py' for e in app.entries if e.kind == 'recipe')\n"
    "shipped = sorted(n for n in os.listdir(os.path.join(cookbook.HERE, 'recipes')) if n.endswith('.py'))\n"
    "if shipped != recipes:\n"
    "    fail('scripts/cookbook/recipes is not the manifest: %s' % sorted(set(shipped) ^ set(recipes)))\n"
    "for entry in app.entries:\n"
    "    if not app.launch(entry):\n"
    "        fail('%s %s did not start: %s' % (entry.kind, entry.name, app.last_error))\n"
    "    for _ in range(" + str(COOKBOOK_FRAMES) + "):\n"
    "        mcrfpy.step(0.016)\n"
    "    if app.running is not entry:\n"
    "        fail('%s %s stopped: %s' % (entry.kind, entry.name, app.last_error))\n"
    "    app.back()\n"
    "    mcrfpy.step(0.016)\n"
    "    if mcrfpy.current_scene is not app.menu:\n"
    "        fail('%s %s: the menu did not come back' % (entry.kind, entry.name))\n"
    "print('COOKBOOK', len(app.entries), len(recipes))\n"
    "sys.exit(0)\n"
)


def check_cookbook(label, cmd, pkg, env, timeout):
    """Fail unless the package's cookbook launcher starts every entry of its own menu."""
    try:
        r = subprocess.run(cmd + ["--headless", "-c", COOKBOOK_PROBE], cwd=pkg, env=env,
                           capture_output=True, text=True, timeout=timeout)
        out, rc = r.stdout + r.stderr, r.returncode
    except subprocess.TimeoutExpired as e:
        out = "".join(s.decode(errors="replace") if isinstance(s, bytes) else (s or "")
                      for s in (e.stdout, e.stderr))
        out, rc = out + "\n(killed after %ds)" % timeout, 124
    line = next((l for l in reversed(out.splitlines()) if l.startswith("COOKBOOK ")), None)
    if rc != 0 or line is None:
        fail("%s: the cookbook launcher (the default game) does not run its own menu from "
             "the package (exit %d):\n%s" % (label, rc, out[-2000:]))
    entries, recipes = line.split()[1:3]
    print("  ok: %s: the cookbook launcher starts all %s entries of its menu (%s recipes from "
          "tests/snippets)" % (label, entries, recipes))


def check_default_boot(label, out, rc, shot_written):
    """Fail unless the default scripts/game.py set its scene up and it drew, with no error.
    (--screenshot runs no frame, #584: a Timer that raises on the first frame is not seen.)"""
    errors = [l for l in ANSI_ESCAPE.sub("", out).splitlines() if BOOT_ERROR.match(l)]
    if rc == 0 and shot_written and not errors:
        print("  ok: %s: the default scripts/game.py boots (--screenshot, windowed) with no error"
              % label)
        return
    why = []
    if rc != 0:
        why.append("exited %d%s" % (rc, " (timed out)" if rc == 124 else ""))
    if not shot_written:
        why.append("wrote no screenshot")
    if errors:
        why.append("printed %r" % errors[-1].strip())
    fail("%s: the default game did not boot: `mcrogueface --screenshot` (no script, so it runs "
         "scripts/game.py) %s; a player launching the package gets this:\n%s"
         % (label, ", ".join(why), out[-2000:]))


def boot_default_desktop(label, cmd, pkg, env, timeout):
    """Start the unpacked package in `pkg` with no script argument (cmd is the binary, or
    wine and the binary), windowed, and check its default game boots."""
    if not env.get("DISPLAY"):
        fail("%s: no X display: the default game is booted windowed, as a player starts it; "
             "run under xvfb-run" % label)
    if not (pkg / "scripts" / "game.py").is_file():
        fail("%s: the package has no scripts/game.py, so it has no default game" % label)
    shot = pkg / SHOT
    if shot.exists():
        shot.unlink()
    try:
        r = subprocess.run(cmd + ["--screenshot", SHOT], cwd=pkg, env=env,
                           capture_output=True, text=True, timeout=timeout)
        out, rc = r.stdout + r.stderr, r.returncode
    except subprocess.TimeoutExpired as e:
        out = "".join(s.decode(errors="replace") if isinstance(s, bytes) else (s or "")
                      for s in (e.stdout, e.stderr))
        out, rc = out + "\n(killed after %ds)" % timeout, 124
    check_default_boot(label, out, rc, shot.is_file() and shot.stat().st_size > 0)


def container_tool():
    for tool in CONTAINER_TOOLS:
        if shutil.which(tool):
            return tool
    fail("neither podman nor docker found; the Linux package is tested in clean containers "
         "(pass --no-clean-distro to skip, for development only)")


def package_backend(pkg):
    """The backend an unpacked Linux package was built with, from the libraries its binary
    links (DT_NEEDED): libSDL3 for sdl3, libsfml for sfml."""
    needed = runtime.elf_needed(Path(pkg) / "mcrogueface")
    found = [b for b, prefix in (("sdl3", "libSDL3.so."), ("sfml", "libsfml-"))
             if any(n.startswith(prefix) for n in needed)]
    if len(found) != 1:
        fail("%s: cannot tell the backend from the binary's libraries %s" % (pkg, needed))
    return found[0]


def check_container_audio(label, out):
    """The sound probe in the container played on a device."""
    if "AUDIO-END " not in out:
        fail("%s: the container did not reach the audio check:\n%s" % (label, out[-1500:]))
    body, _, end = out.split("AUDIO-BEGIN", 1)[1].rpartition("AUDIO-END ")
    arc = int(end.split()[0])
    line = next((l for l in body.splitlines() if l.startswith("AUDIO ")), None)
    if arc != 0 or line is None or line.split()[1] != "True" or NO_AUDIO_DEVICE in body:
        fail("%s: a sound did not play on the container's audio driver (exit %d):\n%s"
             % (label, arc, body[-1500:]))
    print("  ok: %s: a sound plays on the audio device (%s s)" % (label, line.split()[2]))


def smoke_clean_distro(name, pkg, version):
    tool = container_tool()
    backend = package_backend(pkg)
    audio_env, audio_setup = CONTAINER_AUDIO[backend]
    script = CLEAN_DISTRO_SCRIPT.format(packages=ENGINE_PACKAGES[backend] + " " + STDLIB_PACKAGES,
                                         test_packages=TEST_PACKAGES, shot=SHOT,
                                         audio_env=audio_env, audio_setup=audio_setup,
                                         recommended=RECOMMENDED_PACKAGES[backend])
    for image in CLEAN_DISTRO_IMAGES:
        label = "%s on %s" % (name, image.rsplit("/", 1)[-1])
        try:
            r = subprocess.run([tool, "run", "--rm", "-v", "%s:/pkg:ro" % pkg,
                                "-e", "PROBE=" + PROBE, "-e", "AUDIO_PROBE=" + AUDIO_PROBE,
                                image, "bash", "-c", script],
                               capture_output=True, text=True, timeout=900)
        except subprocess.TimeoutExpired:
            fail("%s: container run exceeded 900s" % label)
        out = r.stdout + r.stderr
        if "DEPS-NOT-FOUND" in out:
            fail("%s: unresolved dependencies (run directly, no LD_LIBRARY_PATH):\n%s"
                 % (label, out.split("DEPS-NOT-FOUND", 1)[1][:1500]))
        if "APT-FAILED" in out or "DEPS-OK" not in out:
            fail("%s: container setup failed (image pull or apt-get, not the package) (rc %d):\n%s"
                 % (label, r.returncode, out[-1500:]))
        if "XVFB-FAILED" in out or "BOOT-END " not in out:
            fail("%s: the container did not reach the default-game boot (rc %d):\n%s"
                 % (label, r.returncode, out[-1500:]))
        boot, _, end = out.split("BOOT-BEGIN", 1)[1].split("AUDIO-BEGIN", 1)[0].rpartition("BOOT-END ")
        brc, shot = end.split()[:2]
        check_default_boot(label, boot, int(brc), shot == "yes")
        check_container_audio(label, out)
        check_probe(label, out, r.returncode, version)
        undocumented = sorted({l.split(None, 1)[1] for l in out.splitlines()
                               if l.startswith("UNDOCUMENTED-LIB ")})
        if undocumented:
            fail("%s: the engine loaded libraries no documented package (ENGINE_PACKAGES[%r], "
                 "STDLIB_PACKAGES, README.md) installs; add their packages:\n  %s"
                 % (label, backend, "\n  ".join(undocumented)))
        print("  ok: %s: every library the engine loaded (DT_NEEDED and dlopen) is the package's "
              "or a documented %s package's" % (label, backend))
        loaded = {l.split()[1] for l in out.splitlines() if l.startswith("LOADED ")}
        absent = [n for n in REQUIRED_LOADS[backend] if n not in loaded]
        if absent:
            fail("%s: with the documented packages (ENGINE_PACKAGES[%r]) installed, the engine "
                 "did not load %s: SDL runs without them, losing a driver or feature"
                 % (label, backend, ", ".join(absent)))
        if REQUIRED_LOADS[backend]:
            print("  ok: %s: SDL loaded %s" % (label, ", ".join(REQUIRED_LOADS[backend])))
        loaded = {l.split()[1] for l in out.splitlines() if l.startswith("RECOMMENDED-LOADED ")}
        absent = [n for n in RECOMMENDED_LOADS[backend] if n not in loaded]
        if absent:
            fail("%s: with the recommended packages (%s) installed, SDL did not load %s"
                 % (label, RECOMMENDED_PACKAGES[backend], ", ".join(absent)))
        if RECOMMENDED_PACKAGES[backend]:
            print("  ok: %s: the recommended packages install, and %s load"
                  % (label, ", ".join(RECOMMENDED_LOADS[backend])))


def check_notices(pkg, platform, label):
    """The package carries the license notices and THIRD_PARTY_LICENSES.md covers every
    library and every asset it ships (tools/license_notices.py)."""
    problems = license_notices.check_package(pkg, platform)
    if problems:
        fail("%s: license notices:\n  %s" % (label, "\n  ".join(problems)))
    print("  ok: %s: license notices present, every shipped library and asset listed" % label)


def smoke_linux_dir(pkg, label, version, clean_distro=True):
    """The Linux checks on an unpacked package folder."""
    check_notices(pkg, "linux", label)
    # No sound device on the host runs: OpenAL's (SFML) and SDL's (SDL3) null drivers.
    env = dict(os.environ, ALSOFT_DRIVERS="null", SDL_AUDIO_DRIVER="dummy")
    boot_default_desktop(label, ["./mcrogueface"], pkg, env, timeout=120)
    check_cookbook(label, ["./mcrogueface"], pkg, env, timeout=300)
    r = subprocess.run(["./mcrogueface", "--headless", "-c", PROBE], cwd=pkg, env=env,
                       capture_output=True, text=True, timeout=120)
    check_probe(label, r.stdout + r.stderr, r.returncode, version)
    if clean_distro:
        smoke_clean_distro(label, pkg, version)


def smoke_linux(archive, version, work, clean_distro=True):
    with tarfile.open(archive) as tf:
        # Our own archive; the "data" filter (Python 3.12+, and 3.11.4+) also checks it
        # holds nothing outside its folder.
        tf.extractall(work, **({"filter": "data"} if hasattr(tarfile, "data_filter") else {}))
    smoke_linux_dir(only_dir(work), archive.name, version, clean_distro)


def smoke_windows(archive, version, work):
    if shutil.which("wine") is None:
        fail("%s: wine not found; it is needed to run the Windows package" % archive.name)
    with zipfile.ZipFile(archive) as zf:
        zf.extractall(work)
    smoke_windows_dir(only_dir(work), archive.name, version)


def smoke_windows_dir(pkg, label, version):
    """The Windows checks on an unpacked package folder."""
    check_notices(pkg, "windows", label)
    if list(pkg.glob("python3*.zip")):
        fail("%s: ships a python3NN.zip; the engine imports the stdlib from lib/Python/Lib, "
             "so it is dead weight" % label)
    env = dict(os.environ, WINEDEBUG="-all")
    boot_default_desktop(label, ["wine", "mcrogueface.exe"], pkg, env, timeout=300)
    check_cookbook(label, ["wine", "mcrogueface.exe"], pkg, env, timeout=900)
    r = subprocess.run(["wine", "mcrogueface.exe", "--headless", "-c", PROBE], cwd=pkg, env=env,
                       capture_output=True, text=True, timeout=300)
    check_probe(label, r.stdout + r.stderr, r.returncode, version)


def smoke_wasm(archive, version, work):
    with zipfile.ZipFile(archive) as zf:
        names = zf.namelist()
        if "index.html" not in names or any("/" in n for n in names):
            fail("%s: expected a flat zip with index.html at the root (#474), got %s"
                 % (archive.name, names))
        zf.extractall(work)
    check_notices(work, "web", archive.name)
    if not WASM_VENV_PY.is_file():
        fail("%s: Playwright venv missing (%s); run 'make test-wasm-setup'"
             % (archive.name, WASM_VENV_PY))
    r = subprocess.run([str(WASM_VENV_PY), str(ROOT / "tests" / "wasm" / "run_wasm_tests.py"),
                        "--build-dir", str(work), "--expect-version", version],
                       capture_output=True, text=True, timeout=600)
    out = r.stdout + r.stderr
    # #704: the suite's first check. When it fails, the tests after it fail too (no main
    # loop, no GL context), so its report goes first rather than lost in theirs.
    boot = out.find("[FAIL] default_game_boot")
    if boot >= 0:
        end = out.find("\n  [", boot)
        fail("%s: the default game did not boot in the browser:\n%s"
             % (archive.name, out[boot:end if end >= 0 else boot + 2000]))
    if r.returncode != 0:
        fail("%s: browser tests failed:\n%s" % (archive.name, out[-2000:]))
    print("  ok: %s: flat zip with index.html; the default game boots; browser suite passes at %s"
          % (archive.name, version))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--version", required=True, help="the version every package must report")
    ap.add_argument("--no-clean-distro", action="store_true",
                    help="skip the clean-container run of the Linux package (development only; "
                         "tools/release.sh never passes it)")
    ap.add_argument("archives", nargs="+", type=Path)
    a = ap.parse_args()
    for archive in a.archives:
        archive = archive.resolve()
        if not archive.is_file():
            fail("%s not found" % archive)
        name = archive.name
        if ("-%s-" % a.version) not in name:
            fail("%s is not named for version %s" % (name, a.version))
        with tempfile.TemporaryDirectory(prefix="mcrf-smoke-") as work:
            if name.endswith("-Linux.tar.gz"):
                smoke_linux(archive, a.version, work, not a.no_clean_distro)
            elif name.endswith("-Windows.zip"):
                smoke_windows(archive, a.version, work)
            elif name.endswith("-WASM.zip"):
                smoke_wasm(archive, a.version, work)
            else:
                fail("%s: not a Linux, Windows or WASM release package" % name)
    print("smoke_package: PASS (%d packages)" % len(a.archives))


if __name__ == "__main__":
    main()
