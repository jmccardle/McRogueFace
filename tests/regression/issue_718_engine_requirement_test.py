"""#718: `engine-version` in mcrf.toml says which engine a game needs, and every command that
selects an engine fails before doing any work when the one selected does not satisfy it.

  engine-version = "0.7.0"     exactly that engine (and picks its install, #500)
  engine-version = ">=0.7.0"   that version or newer

Checked here: the version order; malformed values; what a -dev engine satisfies (its version
does not say when in the cycle it was built); that an engine's version is read from the engine
itself (the marker in its binary, else the release's docs/manifest.json); and each command
(run, deps, dist for linux, windows and web, info, init) with an engine from each source. Fake
engines and stand-in emsdk tools: a command that got past the check would leave its mark.
"""
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

import mcrfpy
from mcrf_project import version as v
from mcrf_project.errors import ProjectError
from mcrf_project.locate import locate, locate_web
from mcrf_project.project import Project
from mcrf_project.runtime import Runtime

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def error(fn, *args, **kw):
    """The ProjectError message `fn` raises, or None."""
    try:
        fn(*args, **kw)
    except ProjectError as exc:
        return str(exc)
    return None


ENGINE = Path(sys.executable).resolve()
HERE = mcrfpy.__version__
PY = "%d.%d" % sys.version_info[:2]
BASE_ENV = {k: val for k, val in os.environ.items()
            if k not in ("DISPLAY", "WAYLAND_DISPLAY", "MCROGUEFACE", "XDG_DATA_HOME")}
BASE_ENV["SDL_AUDIO_DRIVER"] = "dummy"


def tool(*args, cwd, **env):
    out = subprocess.run([str(ENGINE), "-m", "mcrf_project"] + [str(a) for a in args], cwd=str(cwd),
                         capture_output=True, text=True, env=dict(BASE_ENV, **env))
    return out.returncode, out.stdout + out.stderr


def stamp(binary, version):
    """What the C++ build compiles in: the marker, NUL-terminated, among other bytes."""
    with open(binary, "ab") as f:
        f.write(b"\n\0" + v.BINARY_MARKER + version.encode() + b"\0rest\0")


def fake_linux(d, version=None):
    d.mkdir(parents=True)
    exe = d / "mcrogueface"
    exe.write_text('#!/bin/sh\necho "FAKE-ENGINE $(dirname "$0")"\nexit 0\n')
    if version:
        stamp(exe, version)
    exe.chmod(0o755)
    (d / "lib").mkdir()
    (d / "lib" / ("libpython%s.so.1.0" % PY)).write_text("")
    return d


def fake_windows(d, version=None):
    d.mkdir(parents=True)
    (d / "mcrogueface.exe").write_bytes(b"")
    if version:
        stamp(d / "mcrogueface.exe", version)
    (d / ("python%s.dll" % PY.replace(".", ""))).write_text("")
    return d


def manifest(d, version):
    (d / "docs").mkdir()
    (d / "docs" / "manifest.json").write_text(json.dumps({"version": version}))
    return d


print("1. the order")
ORDER = ["0.6.9", "0.7.0-dev", "0.7.0-preview.1", "0.7.0-preview.3", "0.7.0-preview.10",
         "0.7.0-rc.1", "0.7.0", "0.7.1-dev", "0.7.1", "0.10.0", "1.0.0"]
check(sorted(reversed(ORDER), key=v.key) == ORDER, "versions sort as released")
check(v.key(HERE) is not None, "the running engine's version, %s, is one" % HERE)
for bad in ("", "0.7", "0.7.0-preview", "0.7.0-preview3", "0.7.0-dev.1", "0.7.0-beta", "v0.7.0",
            "0.7.0 ", "0.07.0", "0.7.0\n"):
    check(v.key(bad) is None, "%r is not a version" % bad)

print("2. what satisfies what")
YES, NO, UNSURE = "yes", "no", "unsure"
for spec, engine, want in (
        (">=0.7.0", "0.7.0", YES), (">=0.7.0", "0.7.1-dev", YES), (">=0.7.0", "0.10.0", YES),
        (">=0.7.0", "0.6.0", NO), (">=0.7.0", "0.7.0-rc.1", NO), (">=0.7.0", "0.7.0-dev", NO),
        (">=0.7.0-dev", "0.7.0-dev", YES), (">=0.7.0-dev", "0.7.0-preview.1", YES),
        (">=0.7.0-dev", "0.6.0", NO),
        (">=0.7.0-preview.3", "0.7.0-preview.10", YES), (">=0.7.0-preview.3", "0.7.0-preview.1", NO),
        (">=0.7.0-preview.3", "0.7.0-dev", UNSURE), (">=0.7.0-rc.1", "0.7.0-dev", UNSURE),
        (">=0.7.0-preview.3", "0.6.1-dev", NO), (">= 0.7.0", "0.7.0", YES),
        ("0.7.0", "0.7.0", YES), ("0.7.0", "0.7.1", NO), ("0.7.0", "0.7.0-dev", NO),
        ("0.7.0-preview.3", "0.7.0-dev", NO), ("0.7.0-dev", "0.7.0-dev", YES)):
    ok, note = v.Requirement(spec).satisfied_by(engine)
    got = NO if not ok else UNSURE if note else YES
    check(got == want, "%-20s %-18s %s%s" % (spec, engine, got, " (%s)" % note if note else ""))
check("development build" in (v.Requirement(">=0.7.0").satisfied_by("0.7.0-dev")[1] or ""),
      "a -dev engine refused for its own final release is told why")

with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp).resolve()
    data = tmp / "data"
    xdg = {"XDG_DATA_HOME": str(data)}
    installs = data / "mcrogueface"
    game = tmp / "game"
    toml = game / "mcrf.toml"

    print("3. init")
    rc, out = tool("init", game, cwd=tmp, **xdg)
    check(rc == 0 and Project(game).config == {"engine-version": ">=" + HERE},
          "a new project requires the version that made it, or newer: %s" % Project(game).config)
    rc, out = tool("info", cwd=game, **xdg)
    check(rc == 0 and ">=" + HERE in out, "and that engine satisfies it\n" + out)
    toml.write_text('engine-version = ">=99.0.0"\n')
    (game / ".mcrf.mk").write_text("untouched")
    rc, out = tool("init", cwd=game, **xdg)
    check(rc == 1 and ">=99.0.0" in out and (game / ".mcrf.mk").read_text() == "untouched"
          and toml.read_text() == 'engine-version = ">=99.0.0"\n',
          "init with an engine too old for the project is refused and writes nothing\n" + out)
    toml.write_text('engine-version = "0.3.4"\n')
    rc, out = tool("init", cwd=game, **xdg)
    check(rc == 0, "an exact pin on another engine does not stop init: the pin picks the engine")

    (game / "scripts" / "game.py").write_text("import sys\nprint('GAME RAN')\nsys.exit(0)\n")

    print("4. a malformed value")
    for bad in ("", "0.7", ">0.7.0", "==0.7.0", ">=", ">=0.7.0,<0.8.0", "0.7.0-preview3", "latest"):
        toml.write_text('engine-version = "%s"\n' % bad)
        rc, out = tool("run", cwd=game, **xdg)
        check(rc == 1 and "engine-version" in out and repr(bad) in out and "GAME RAN" not in out
              and "Traceback" not in out, "%r is an error: %s" % (bad, out.strip()[-150:]))
    toml.write_text("engine-version = 0.7\n")
    rc, out = tool("run", cwd=game, **xdg)
    check(rc == 1 and "must be a string" in out, "a number is an error")

    print("5. every command refuses the running engine, before doing anything")
    toml.write_text('engine-version = ">=99.0.0"\nrequirements = ["nothing"]\n')
    fake_linux(installs / "99.1.0", "99.1.0")
    fake_linux(installs / "98.0.0", "98.0.0")
    bindir = tmp / "bin"
    bindir.mkdir()
    for name in ("emcmake", "emmake"):
        (bindir / name).write_text("#!/bin/sh\ntouch %s\nexit 1\n" % (tmp / "emsdk-ran"))
        (bindir / name).chmod(0o755)
    path = str(bindir) + os.pathsep + BASE_ENV.get("PATH", "")
    for args in (("run", "--", "--headless"), ("deps",), ("dist",), ("dist", "--platform", "linux"),
                 ("dist", "--platform", "web"), ("info",)):
        rc, out = tool(*args, cwd=game, PATH=path, **xdg)
        check(rc == 1 and ">=99.0.0" in out and HERE in out and str(ENGINE.parent) in out
              and "running engine" in out and "--engine" in out and "$MCROGUEFACE" in out
              and str(installs / "99.1.0") in out and "98.0.0" not in out and "Traceback" not in out,
              "%s names the requirement, the engine, its version and path, and the way out\n%s"
              % (" ".join(args), out))
        check("GAME RAN" not in out and not (game / "dist").exists() and not (game / ".venv").exists()
              and not (game / "build-web").exists() and not (tmp / "emsdk-ran").exists(),
              "%s did nothing" % " ".join(args))

    print("6. an engine chosen explicitly is checked too")
    toml.write_text('engine-version = ">=99.0.0"\n')
    old = fake_linux(tmp / "old", "98.0.0")
    new = fake_linux(tmp / "new", "99.0.0")
    for label, args, env in (("--engine", ("run", "--engine", old), {}),
                             ("$MCROGUEFACE", ("run",), {"MCROGUEFACE": str(old)})):
        rc, out = tool(*args, cwd=game, **dict(xdg, **env))
        check(rc == 1 and "98.0.0" in out and str(old) in out and "FAKE-ENGINE" not in out,
              "%s naming an older engine is refused\n%s" % (label, out))
    rc, out = tool("run", "--engine", new, cwd=game, **xdg)
    check(rc == 0 and "FAKE-ENGINE %s" % new in out, "--engine naming a new enough one runs\n" + out)
    toml.write_text('engine-version = "99.0.0"\n')
    rc, out = tool("run", "--engine", old, cwd=game, **xdg)
    check(rc == 1 and "99.0.0" in out and "FAKE-ENGINE" not in out,
          "an exact pin holds for --engine too\n" + out)
    toml.write_text('engine = "%s"\nengine-version = ">=99.0.0"\n' % old)
    rc, out = tool("run", cwd=game, **xdg)
    check(rc == 1 and str(old) in out and "FAKE-ENGINE" not in out, "so does `engine` in mcrf.toml")

    print("7. the version is the engine's own, not a name or a guess")
    check(Runtime(ENGINE.parent).version == HERE, "the running engine")
    check(v.binary_version(ENGINE) == HERE, "this build's binary carries the marker: %s"
          % v.binary_version(ENGINE))
    check(Runtime(manifest(fake_linux(tmp / "release"), "0.6.0")).version == "0.6.0",
          "a release from before the marker: its docs/manifest.json")
    toml.write_text('engine-version = ">=0.1.0"\n')
    mute = fake_linux(tmp / "mute")
    rc, out = tool("run", "--engine", mute, cwd=game, **xdg)
    check(rc == 1 and "cannot tell" in out and str(mute) in out and "FAKE-ENGINE" not in out,
          "an engine that cannot say its version is refused, not passed\n" + out)
    toml.write_text("")
    rc, out = tool("run", "--engine", mute, cwd=game, **xdg)
    check(rc == 0 and "FAKE-ENGINE" in out, "with no requirement it runs, as before")
    fake_linux(installs / "97.0.0", "96.0.0")
    toml.write_text('engine-version = "97.0.0"\n')
    rc, out = tool("run", cwd=game, **xdg)
    check(rc == 1 and "96.0.0" in out and "FAKE-ENGINE" not in out,
          "an install whose directory name is not its version is refused\n" + out)

    print("8. a -dev engine and a pre-release of its cycle: runs, and says it cannot tell")
    dev = fake_linux(tmp / "dev", "99.0.0-dev")
    toml.write_text('engine-version = ">=99.0.0-preview.2"\n')
    rc, out = tool("run", "--engine", dev, cwd=game, **xdg)
    check(rc == 0 and "FAKE-ENGINE" in out and "WARNING" in out and "99.0.0-dev" in out,
          "accepted with a warning\n" + out)
    toml.write_text('engine-version = ">=99.0.0"\n')
    rc, out = tool("run", "--engine", dev, cwd=game, **xdg)
    check(rc == 1 and "development build" in out and "FAKE-ENGINE" not in out,
          "refused for the final release, saying why\n" + out)

    print("9. the target platform's engine")
    project = Project(game)
    tree = tmp / "tree"
    (tree / "src").mkdir(parents=True)
    (tree / "CMakeLists.txt").write_text("")
    header = tree / "src" / "McRogueFaceVersion.h"
    header.write_text('#pragma once\n#define MCRFPY_VERSION "99.0.0"\n')
    running = Runtime(fake_linux(tree / "build", "99.0.0"))
    fake_windows(tree / "build-windows", "98.0.0")
    for d in ("build", "build-windows"):
        (tree / d / "CMakeCache.txt").write_text("MCRF_BACKEND:STRING=sdl3\nCMAKE_BUILD_TYPE:STRING=Release\n")
    err = error(locate, project, "windows", running=running, environ=xdg)
    check(err and "98.0.0" in err and str(tree / "build-windows") in err,
          "a stale Windows build beside a good engine is refused: %s" % err)
    fake = tree / "build-windows" / "mcrogueface.exe"
    fake.write_bytes(b"")
    stamp(fake, "99.0.0")
    for spec in (">=99.0.0", "99.0.0"):
        toml.write_text('engine-version = "%s"\n' % spec)
        found = locate(project, "windows", running=running, environ=xdg)
        check(found.source == "source tree" and found.runtime.dir == tree / "build-windows",
              "a rebuilt one is taken for %s: %s" % (spec, found.describe()))
    fake_windows(tmp / "wdata" / "mcrogueface" / "98.5.0", "98.5.0")
    toml.write_text('engine-version = ">=99.0.0"\n')
    err = error(locate, project, "windows", running=Runtime(new),
                environ={"XDG_DATA_HOME": str(tmp / "wdata")})
    check(err and "98.5.0" in err, "the newest Windows install is checked: %s" % err)

    # A web build compiles the source tree, so what the tree says it is counts.
    found = locate_web(project, running=running, environ=xdg)
    check(found.runtime.dir == tree / "build", "web: the running engine's tree: %s" % found.describe())
    header.write_text('#define MCRFPY_VERSION "98.0.0"\n')
    err = error(locate_web, project, running=running, environ=xdg)
    check(err and "98.0.0" in err and str(tree) in err,
          "web: a source tree at another version than its build is refused: %s" % err)

    print("10. dist checks every platform before packaging one; web obeys --engine")
    toml.write_text('engine-version = ">=%s"\n' % HERE)
    old_windows = fake_windows(tmp / "oldwin", "0.0.1")
    rc, out = tool("dist", "--platform", "linux", "--platform", "windows", cwd=game,
                   MCROGUEFACE=str(old_windows), **xdg)
    check(rc == 1 and "0.0.1" in out and "packaging" not in out and not (game / "dist").exists(),
          "a bad Windows engine stops dist before the Linux package is made\n" + out)
    toml.write_text("")
    rc, out = tool("dist", "--platform", "web", "--engine", new, cwd=game, PATH=path, **xdg)
    check(rc == 1 and str(new) in out and not (tmp / "emsdk-ran").exists(),
          "dist --platform web used to ignore --engine and build the running engine\n" + out)

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
