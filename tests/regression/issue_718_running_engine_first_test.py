"""#718: the engine running `mcrogueface -m mcrf_project` is the default for run/dist/deps/info.

Before the fix, an engine installed under ~/.local/share/mcrogueface/<version>/ beat the
running one: `/path/to/0.5.1-dev/mcrogueface -m mcrf_project run` ran an installed 0.3.4.
Now the order is --engine, $MCROGUEFACE, `engine` in mcrf.toml, `engine-version` in
mcrf.toml, the running engine (for another platform's package: the Windows build of its
backend beside it in its source tree, #773), and only then the newest per-user install. Fake engines tell them apart.
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

import mcrfpy
from mcrf_project.errors import ProjectError
from mcrf_project.locate import locate
from mcrf_project.project import Project
from mcrf_project.runtime import Runtime

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


ENGINE = Path(sys.executable).resolve()
PY = "%d.%d" % sys.version_info[:2]
BASE_ENV = {k: v for k, v in os.environ.items()
            if k not in ("DISPLAY", "WAYLAND_DISPLAY", "MCROGUEFACE", "XDG_DATA_HOME")}
BASE_ENV["ALSOFT_DRIVERS"] = "null"
BASE_ENV["SDL_AUDIO_DRIVER"] = "dummy"


def tool(*args, cwd, **env):
    out = subprocess.run([str(ENGINE), "-m", "mcrf_project"] + list(args), cwd=str(cwd),
                         capture_output=True, text=True, timeout=120, env=dict(BASE_ENV, **env))
    return out.returncode, out.stdout + out.stderr


def fake_linux(directory):
    directory.mkdir(parents=True)
    exe = directory / "mcrogueface"
    exe.write_text('#!/bin/sh\necho "FAKE-ENGINE $(dirname "$0")"\n')
    exe.chmod(0o755)
    (directory / "lib").mkdir()
    (directory / "lib" / ("libpython%s.so.1.0" % PY)).write_text("")
    return directory


def fake_windows(directory):
    directory.mkdir(parents=True)
    (directory / "mcrogueface.exe").write_text("")
    (directory / ("python%s.dll" % PY.replace(".", ""))).write_text("")
    return directory


with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp).resolve()
    data = tmp / "data"
    xdg = {"XDG_DATA_HOME": str(data)}
    root = data / "mcrogueface"
    game = tmp / "game"
    rc, out = tool("init", str(game), cwd=tmp, **xdg)
    check(rc == 0, "init works (%d)\n%s" % (rc, out))
    (game / "scripts" / "game.py").write_text("import sys\nprint('GAME RAN')\nsys.exit(0)\n")
    (game / "mcrf.toml").write_text("")

    # The reported case: older and newer engines installed, none asked for.
    for v in ("0.3.4", "99.0.0"):
        fake_linux(root / v)
    rc, out = tool("info", cwd=game, **xdg)
    check(rc == 0 and "running engine" in out and str(ENGINE.parent) in out and "FAKE" not in out,
          "info chooses the running engine over installed ones\n" + out)
    rc, out = tool("run", "--", "--headless", cwd=game, **xdg)
    check(rc == 0 and "GAME RAN" in out and "FAKE-ENGINE" not in out,
          "run uses the running engine, not an installed one\n" + out)

    # $MCROGUEFACE is still an explicit override of the running engine.
    rc, out = tool("run", cwd=game, MCROGUEFACE=str(root / "0.3.4"), **xdg)
    check(rc == 0 and "FAKE-ENGINE %s" % (root / "0.3.4") in out, "$MCROGUEFACE beats the running engine")

    # engine-version picks the running engine when it is that version, else the install.
    fake_linux(root / mcrfpy.__version__)
    (game / "mcrf.toml").write_text('engine-version = "%s"\n' % mcrfpy.__version__)
    rc, out = tool("info", cwd=game, **xdg)
    check(rc == 0 and "running engine" in out and str(ENGINE.parent) in out,
          "engine-version naming the running engine's version chooses the running engine\n" + out)
    (game / "mcrf.toml").write_text('engine-version = "0.3.4"\n')
    rc, out = tool("run", cwd=game, **xdg)
    check(rc == 0 and "FAKE-ENGINE %s" % (root / "0.3.4") in out,
          "engine-version naming another version still chooses that install\n" + out)

    # Another platform's package: the running (Linux) engine can't make it, so installs are
    # searched, newest first (a release beats its -dev), wrong-platform installs passed over.
    project = Project(game)
    (game / "mcrf.toml").write_text("")
    running = Runtime(fake_linux(tmp / "release" / "engine"))   # no source tree beside it
    try:
        locate(project, "windows", running=running, environ=xdg)
        check(False, "only linux installs: there is no windows engine")
    except ProjectError as exc:
        check("linux engine" in str(exc), "a windows package passes over linux installs: %s" % exc)
    wdata = tmp / "wdata"
    wroot = wdata / "mcrogueface"
    for v in ("0.3.9", "0.3.10-dev", "0.3.10", "0.2.0"):
        fake_windows(wroot / v)
    fake_linux(wroot / "0.4.0")
    wenv = {"XDG_DATA_HOME": str(wdata)}
    found = locate(project, "windows", running=running, environ=wenv)
    check(found.source == "user install" and found.runtime.dir == wroot / "0.3.10",
          "windows package: the newest windows install (0.3.10 > its -dev > 0.3.9; linux 0.4.0 "
          "passed over): %s" % found.describe())
    check(locate(project, running=running, environ=wenv).source == "running engine",
          "linux: the running engine, with installs present")

    # A running engine in a source tree: its build-windows/ beats the installs. Both are
    # builds of one backend, as their CMake caches say (#773 picks the sibling by backend;
    # issue_773_backend_sibling_test.py has the rest).
    tree = tmp / "tree"
    (tree / "src").mkdir(parents=True)
    (tree / "CMakeLists.txt").write_text("")
    in_tree = Runtime(fake_linux(tree / "build"))
    fake_windows(tree / "build-windows")
    for d in ("build", "build-windows"):
        (tree / d / "CMakeCache.txt").write_text("MCRF_BACKEND:STRING=sfml\nCMAKE_BUILD_TYPE:STRING=Release\n")
    found = locate(project, "windows", running=in_tree, environ=wenv)
    check(found.source == "source tree" and found.runtime.dir == tree / "build-windows",
          "windows package: build-windows/ beside the running engine beats installs: %s"
          % found.describe())

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
