#!/usr/bin/env python3
"""Smoke-test release packages the way a user gets them (#475).

Each archive is unpacked into a fresh directory outside the source tree and run from
there, so nothing resolves against the build tree:

  *-Linux.tar.gz     ./mcrogueface; then, in clean Debian 13 and Ubuntu 24.04
                     containers with only the documented packages installed (ENGINE_PACKAGES
                     and STDLIB_PACKAGES), the same checks run
                     directly (no run.sh, no LD_LIBRARY_PATH), `ldd` finding every dependency
                     of every ELF in the package (#525), a sound playing on the container's
                     audio driver, and every library the engine loaded at run time, dlopen
                     included (SDL opens its window-system and audio libraries by name, #731),
                     coming from a documented package (needs podman or docker,
                     --no-clean-distro skips it); then the optional tier: no tray without
                     the optional packages, a working tray with them (#732)
  *-Windows.zip      wine mcrogueface.exe   (needs wine); a tray icon made and closed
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
# is what the engine needs to start, the second what some stdlib modules need (the Python
# extension modules under lib/Python/). The package ships everything else: its
# DT_NEEDED closure (runtime.py).
#
# The engine links FreeType and no window-system library; SDL opens the rest with dlopen (libX11
# and its extensions, GL, ALSA; #732: libX11 too), and runs without one it cannot
# open (no cursors without Xcursor, say): the container run requires REQUIRED_LOADS, the
# libraries of the drivers and features tools/sdl3_common.sh asserts SDL was built with, to
# be loaded, and every library loaded to come from a documented package. libgl1 brings Mesa's
# GLX driver on both distros.
CLEAN_DISTRO_IMAGES = ("docker.io/library/debian:13-slim", "docker.io/library/ubuntu:24.04")
ENGINE_PACKAGES = ("libx11-6 libxext6 libxcursor1 libxi6 libxfixes3 libxrandr2 libgl1 "
                   "libfreetype6 libasound2t64")
STDLIB_PACKAGES = ("libsqlite3-0 libssl3t64 libffi8 libreadline8t64 libgdbm6t64 libncursesw6 "
                   "libuuid1 libbz2-1.0 liblzma5 libzstd1")
REQUIRED_LOADS = ("libX11.so.6", "libXext.so.6", "libXcursor.so.1", "libXi.so.6",
                  "libXfixes.so.3", "libXrandr.so.2", "libGL.so.1", "libasound.so.2")
# Recommended, documented in README.md beside ENGINE_PACKAGES: the sound servers' client
# libraries (SDL plays through PipeWire or PulseAudio when one runs, else ALSA) and native
# Wayland (with EGL). The gate installs them after the checks above (so they are not needed to
# pass them) and requires the audio libraries among them to load: RECOMMENDED_LOADS, the
# libraries SDL opens for its PipeWire and PulseAudio drivers.
RECOMMENDED_PACKAGES = ("libpipewire-0.3-0t64 libpulse0 libwayland-client0 libwayland-cursor0 "
                        "libwayland-egl1 libxkbcommon0 libdecor-0-0 libegl1")
RECOMMENDED_LOADS = ("libpipewire-0.3.so.0", "libpulse.so.0")
# Optional, the third list in README.md (#732 S4a): what mcrfpy.Tray needs on Linux. SDL loads
# AppIndicator and GTK 3 with dlopen when the first tray is made, and only then. The gate first
# requires the tray probe to raise without them, naming these packages (so nothing else installs
# them by accident and the message tells a user what to install); then installs them, after the
# recommended phase, and requires a tray to be made, used and closed, OPTIONAL_LOADS to load, and
# every library that run loaded to come from a documented package (the three lists and what the
# first list installed) or from the optional packages' own dependency closure (DEPENDS_CLOSURE;
# GTK brings about 60). The run has SDL's dummy audio driver, so that what it loads is the tray's.
# The probe cannot open the menu (no tray host shows it), so a library GTK loads only to lay a
# menu out (Pango's fontconfig modules, say) is not gated.
OPTIONAL_PACKAGES = "libgtk-3-0t64 libayatana-appindicator3-1"
OPTIONAL_LOADS = ("libayatana-appindicator3.so.1", "libgtk-3.so.0")
# The audio device in the container, which has no sound card or server: SDL's real ALSA
# driver on ALSA's null PCM (sound is consumed and dropped), so libasound is loaded and a
# device opens, as on a machine with a card.
CONTAINER_AUDIO_SETUP = "printf 'pcm.!default { type null }\\n' > /root/.asoundrc"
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
run() {{ tag=$1; shift; env DISPLAY=:99 LD_DEBUG=files LD_DEBUG_OUTPUT=/tmp/ld-$tag timeout 120 ./mcrogueface "$@"; }}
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
printf '%s' "$TRAY_PROBE" > /tmp/tray_probe.py
echo "TRAY-BEFORE-BEGIN"
run traybefore /tmp/tray_probe.py 2>&1 || echo "TRAY-RC $?"
echo "TRAY-BEFORE-END"
if [ -n "{recommended}" ]; then
    apt-get install -y -qq --no-install-recommends {recommended} >/dev/null \\
        || {{ echo "APT-FAILED install of the recommended packages"; exit 5; }}
    run recommended --headless --audio-on -c "$AUDIO_PROBE" >/dev/null 2>&1 || true
    for lib in $(loaded recommended); do echo "RECOMMENDED-LOADED $(basename "$lib")"; done
fi
apt-get install -y -qq --no-install-recommends {optional} >/dev/null \\
    || {{ echo "APT-FAILED install of the optional packages"; exit 5; }}
# The optional packages' own dependency closure (DEPENDS_CLOSURE), not what installing them
# added: a dependency the test packages had already installed is theirs too.
printf '%s' "$DEPENDS_CLOSURE" > /tmp/closure.sh
bash /tmp/closure.sh {optional} > /tmp/closure.txt || {{ echo "CLOSURE-FAILED"; exit 5; }}
printf '%s\\n' {recommended} {optional} | sort -u - /tmp/documented.txt /tmp/closure.txt > /tmp/allowed.txt
echo "TRAY-AFTER-BEGIN"
SDL_AUDIO_DRIVER=dummy run trayafter /tmp/tray_probe.py 2>&1 || echo "TRAY-RC $?"
echo "TRAY-AFTER-END"
for lib in $(loaded trayafter); do
    case "$lib" in /pkg/*) continue ;; esac
    owner=$(dpkg -S "$(readlink -f "$lib")" 2>/dev/null || dpkg -S "$lib" 2>/dev/null || true)
    owner=${{owner%%:*}}
    grep -qx "${{owner:-none}}" /tmp/allowed.txt || echo "OPTIONAL-UNDOCUMENTED-LIB ${{owner:-no package}} $lib"
    echo "OPTIONAL-LOADED $(basename "$lib")"
done | sort -u
kill %1 2>/dev/null || true
exit $rc
"""

# The hard dependency closure of the packages given as arguments (inside the container; bash, awk
# and apt-cache only), one package a line. A Depends/Pre-Depends with one candidate is followed;
# of an alternative (a | b) or a virtual package, only the candidates that are installed, which
# are the ones satisfying it. Recommends, Suggests and the rest are not dependencies.
DEPENDS_CLOSURE = r"""set -e
dpkg-query -W -f '${db:Status-Abbrev} ${Package}\n' | awk '$1 == "ii" {print $2}' \
    | sed 's/:.*//' | sort -u > /tmp/installed.txt
seen=" "
queue="$*"
while [ -n "$queue" ]; do
    next=""
    for p in $queue; do
        case "$seen" in *" $p "*) continue ;; esac
        seen="$seen$p "
        echo "$p"
        deps=$(apt-cache depends --no-recommends --no-suggests --no-conflicts --no-breaks \
                   --no-replaces --no-enhances "$p" | awk -v installed=/tmp/installed.txt '
            BEGIN { while ((getline l < installed) > 0) ok[l] = 1 }
            function flush(   i) {
                if (n == 1 && !virt) print grp[1]
                else for (i = 1; i <= n; i++) if (grp[i] in ok) print grp[i]
                n = 0; virt = 0
            }
            /^ [ |](Pre)?Depends: / {
                if (!cont) flush()
                cont = (substr($0, 2, 1) == "|")
                name = $2; sub(/:.*/, "", name)
                providers = (name ~ /^</)
                if (providers) virt = 1; else grp[++n] = name
                next
            }
            /^    [^ ]/ && providers { name = $1; sub(/:.*/, "", name); grp[++n] = name; next }
            { providers = 0 }
            END { flush() }')
        next="$next $deps"
    done
    queue=$next
done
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

# A tray icon (#732 S4a), run windowed as a main script (a tray needs the window system): made,
# given a checkbox in a submenu, read back and closed. Without the optional packages Tray()
# raises RuntimeError naming them: TRAY-ABSENT and the message.
TRAY_PROBE = (
    "import mcrfpy, sys\n"
    "try:\n"
    "    t = mcrfpy.Tray(icon='assets/kenney_tinydungeon.png')\n"
    "except RuntimeError as e:\n"
    "    print('TRAY-ABSENT', e)\n"
    "    sys.exit(0)\n"
    "e = t.add('Hi')\n"
    "deep = t.add_submenu('More').add('Deep', checked=True)\n"
    "e.label = 'Hello'\n"
    "print('TRAY-OK', e.label, deep.checked, len(mcrfpy.trays))\n"
    "t.close()\n"
    "print('TRAY-CLOSED', t.closed, len(mcrfpy.trays))\n"
    "sys.exit(0)\n"
)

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
    script = CLEAN_DISTRO_SCRIPT.format(packages=ENGINE_PACKAGES + " " + STDLIB_PACKAGES,
                                         test_packages=TEST_PACKAGES, shot=SHOT,
                                         audio_setup=CONTAINER_AUDIO_SETUP,
                                         recommended=RECOMMENDED_PACKAGES,
                                         optional=OPTIONAL_PACKAGES)
    for image in CLEAN_DISTRO_IMAGES:
        label = "%s on %s" % (name, image.rsplit("/", 1)[-1])
        try:
            r = subprocess.run([tool, "run", "--rm", "-v", "%s:/pkg:ro" % pkg,
                                "-e", "PROBE=" + PROBE, "-e", "AUDIO_PROBE=" + AUDIO_PROBE,
                                "-e", "TRAY_PROBE=" + TRAY_PROBE,
                                "-e", "DEPENDS_CLOSURE=" + DEPENDS_CLOSURE,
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
            fail("%s: the engine loaded libraries no documented package (ENGINE_PACKAGES, "
                 "STDLIB_PACKAGES, README.md) installs; add their packages:\n  %s"
                 % (label, "\n  ".join(undocumented)))
        print("  ok: %s: every library the engine loaded (DT_NEEDED and dlopen) is the package's "
              "or a documented package's" % label)
        loaded = {l.split()[1] for l in out.splitlines() if l.startswith("LOADED ")}
        absent = [n for n in REQUIRED_LOADS if n not in loaded]
        if absent:
            fail("%s: with the documented packages (ENGINE_PACKAGES) installed, the engine "
                 "did not load %s: SDL runs without them, losing a driver or feature"
                 % (label, ", ".join(absent)))
        print("  ok: %s: SDL loaded %s" % (label, ", ".join(REQUIRED_LOADS)))
        loaded = {l.split()[1] for l in out.splitlines() if l.startswith("RECOMMENDED-LOADED ")}
        absent = [n for n in RECOMMENDED_LOADS if n not in loaded]
        if absent:
            fail("%s: with the recommended packages (%s) installed, SDL did not load %s"
                 % (label, RECOMMENDED_PACKAGES, ", ".join(absent)))
        print("  ok: %s: the recommended packages install, and %s load"
              % (label, ", ".join(RECOMMENDED_LOADS)))
        check_container_tray(label, out)


def section(out, name):
    """The text between NAME-BEGIN and NAME-END in a container's output (None if absent)."""
    if name + "-BEGIN" not in out or name + "-END" not in out:
        return None
    return out.split(name + "-BEGIN", 1)[1].split(name + "-END", 1)[0]


def check_tray_made(label, body):
    """The tray probe made, used and closed a tray (TRAY_PROBE)."""
    ok = next((l for l in body.splitlines() if l.startswith("TRAY-OK ")), None)
    closed = next((l for l in body.splitlines() if l.startswith("TRAY-CLOSED ")), None)
    if ok is None or ok.split()[1:] != ["Hello", "True", "1"] or closed is None \
            or closed.split()[1:] != ["True", "0"] or "TRAY-RC" in body:
        fail("%s: a tray icon could not be made, used and closed:\n%s" % (label, body[-2000:]))
    print("  ok: %s: a tray icon is made, its menu (a submenu, a checkbox) read and written, "
          "and closed" % label)


def check_container_tray(label, out):
    """The optional tier (#732 S4a): no tray without OPTIONAL_PACKAGES, and the message names
    them; with them, a tray works and loads only documented packages' libraries."""
    before = section(out, "TRAY-BEFORE")
    if before is None:
        fail("%s: the container did not reach the tray probe:\n%s" % (label, out[-1500:]))
    line = next((l for l in before.splitlines() if l.startswith("TRAY-ABSENT ")), None)
    if line is None or "TRAY-RC" in before or not all(p in line for p in OPTIONAL_PACKAGES.split()):
        fail("%s: without the optional packages, Tray() must raise RuntimeError naming them (%s):\n%s"
             % (label, OPTIONAL_PACKAGES, before[-2000:]))
    print("  ok: %s: without the optional packages Tray() raises, naming them" % label)
    after = section(out, "TRAY-AFTER")
    if after is None:
        fail("%s: the optional packages (%s) did not install, or the tray probe did not run:\n%s"
             % (label, OPTIONAL_PACKAGES, out[-1500:]))
    check_tray_made(label, after)
    undocumented = sorted({l.split(None, 1)[1] for l in out.splitlines()
                           if l.startswith("OPTIONAL-UNDOCUMENTED-LIB ")})
    if undocumented:
        fail("%s: the tray loaded libraries that neither a documented package nor the recommended "
             "and optional packages' dependencies install:\n  %s" % (label, "\n  ".join(undocumented)))
    loaded = {l.split()[1] for l in out.splitlines() if l.startswith("OPTIONAL-LOADED ")}
    absent = [n for n in OPTIONAL_LOADS if n not in loaded]
    if absent:
        fail("%s: with the optional packages (%s) installed, a tray did not load %s"
             % (label, OPTIONAL_PACKAGES, ", ".join(absent)))
    print("  ok: %s: the optional packages install, a tray loads %s, and every library it loaded "
          "is documented or theirs" % (label, ", ".join(OPTIONAL_LOADS)))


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
    # No sound device on the host runs: SDL's dummy driver.
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy")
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
    # #732 S4a: a tray icon is made and destroyed (Windows has its tray always).
    probe = pkg / "smoke_tray_probe.py"
    probe.write_text(TRAY_PROBE)
    try:
        r = subprocess.run(["wine", "mcrogueface.exe", probe.name], cwd=pkg, env=env,
                           capture_output=True, text=True, timeout=300)
    finally:
        probe.unlink()
    body = r.stdout + r.stderr + ("" if r.returncode == 0 else "\nTRAY-RC %d" % r.returncode)
    check_tray_made(label, body)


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
