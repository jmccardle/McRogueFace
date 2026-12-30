"""#773: another platform's package, and a game's web build, have the running engine's backend.

`mcrf_project dist --platform windows`, run with the engine from build-sdl3/, packaged the
Windows engine from build-windows/, a build of the other backend: the source-tree rule looked
for that one directory name. And `dist --platform web` configured the game's web build for the
other backend whatever the engine was. Since #731 (B10) the SDL3 backend is the only one with a
Windows or web build; a build directory of a removed backend ("old" here) can still be on disk.
Now:

  1. the Windows sibling is the source tree's Release Windows build whose CMake cache has the
     running engine's MCRF_BACKEND (also read from its cache), whatever its directory is called;
     a Debug build and another backend's build are passed over
  2. no such build is an error naming the backend and the make target, never the other
     backend's build and never an install; two are an error asking for --engine; an engine of
     a backend with no Windows build (null, a removed one) is refused, saying so
  3. a build without MCRF_BACKEND in its cache (configured before backends) is an error
  4. the web build is configured with -DMCRF_BACKEND=<the engine's> (stand-in emcmake/emmake
     record the command line; nothing is compiled); another backend's engine is refused

Fake engines and stand-in builds: no Windows build or emsdk needed.
"""
import os
import stat
import subprocess
import sys
import tempfile
from pathlib import Path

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


def cache(d, backend, kind="Release", web=False):
    lines = ["CMAKE_BUILD_TYPE:STRING=%s" % kind]
    if backend is not None:
        lines.append("MCRF_BACKEND:STRING=%s" % backend)
    if web:
        lines.append("EMSCRIPTEN:INTERNAL=1")
    (d / "CMakeCache.txt").write_text("\n".join(lines) + "\n")
    return d


def fake_linux(d, backend, kind="Release"):
    d.mkdir(parents=True)
    exe = d / "mcrogueface"
    exe.write_text("#!/bin/sh\n")
    exe.chmod(0o755)
    (d / "lib").mkdir()
    (d / "lib" / ("libpython%s.so.1.0" % PY)).write_text("")
    return cache(d, backend, kind)


def fake_windows(d, backend, kind="Release"):
    d.mkdir(parents=True)
    (d / "mcrogueface.exe").write_text("")
    (d / ("python%s.dll" % PY.replace(".", ""))).write_text("")
    return cache(d, backend, kind)


def tree(root):
    (root / "src").mkdir(parents=True)
    (root / "CMakeLists.txt").write_text("")
    return root


def located(project, running, environ):
    try:
        return locate(project, "windows", running=running, environ=environ), None
    except ProjectError as exc:
        return None, str(exc)


with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp).resolve()
    game = tmp / "game"
    r = subprocess.run([str(ENGINE), "-m", "mcrf_project", "init", str(game)], cwd=str(tmp),
                       capture_output=True, text=True,
                       env=dict(os.environ, XDG_DATA_HOME=str(tmp / "nodata")))
    check(r.returncode == 0, "init works (%d)%s" % (r.returncode, "" if r.returncode == 0 else "\n" + r.stdout + r.stderr))
    (game / "mcrf.toml").write_text("")   # no engine-version: these fakes have none (#718)
    project = Project(game)
    # A Windows install that the old code would have reached: never used from a source tree.
    data = tmp / "data"
    fake_windows(data / "mcrogueface" / "9.9.9", "sdl3")
    env = {"XDG_DATA_HOME": str(data)}

    print("1. the sibling of the running engine's backend, whatever it is called")
    t = tree(tmp / "t1")
    sdl3 = Runtime(fake_linux(t / "build", "sdl3"))
    fake_windows(t / "build-windows", "old")
    fake_windows(t / "build-windows-sdl3", "sdl3")
    fake_windows(t / "build-windows-debug", "sdl3", kind="Debug")
    (t / "build-wasm-game").mkdir()
    cache(t / "build-wasm-game", "sdl3", web=True)   # a build, not a Windows engine
    (t / "build-deps").mkdir()
    (t / "build-deps" / "CMakeCache.txt").write_text("CMAKE_BUILD_TYPE:STRING=Release\n")
    found, err = located(project, sdl3, env)
    check(found is not None and found.runtime.dir == t / "build-windows-sdl3"
          and found.source == "source tree" and "sdl3" in found.detail,
          "an SDL3 engine packages build-windows-sdl3 (the Debug build and the old backend's "
          "build-windows passed over): %s" % (found.describe() if found else err))
    os.rename(t / "build-windows-sdl3", t / "win-sdl3-anything")
    found, err = located(project, sdl3, env)
    check(found is not None and found.runtime.dir == t / "win-sdl3-anything",
          "the name does not matter, the cache does: %s" % (found.describe() if found else err))

    print("2. a missing sibling is an error, not the other backend's build or an install")
    t2 = tree(tmp / "t2")
    sdl3_only = Runtime(fake_linux(t2 / "build", "sdl3"))
    fake_windows(t2 / "build-windows", "old")
    found, err = located(project, sdl3_only, env)
    check(found is None and err and "sdl3" in err and "make windows`" in err
          and "build-windows: old" in err and "9.9.9" not in err,
          "SDL3 engine, only another backend's Windows build: refused, naming the backend, what "
          "is there and `make windows`, the install not used: %s" % (err or found.describe()))
    fake_windows(t2 / "build-windows-2", "sdl3")
    fake_windows(t2 / "build-windows-3", "sdl3")
    found, err = located(project, sdl3_only, env)
    check(found is None and err and "more than one" in err and "--engine" in err,
          "two matching builds: refused, asking for --engine: %s" % (err or found.describe()))
    for label, backend in (("null", "null"), ("a removed backend's", "old")):
        t3 = tree(tmp / ("t3-" + backend))
        other = Runtime(fake_linux(t3 / "build", backend))
        fake_windows(t3 / "build-windows", backend)
        found, err = located(project, other, env)
        check(found is None and err and ("%s-backend build" % backend) in err
              and "no windows build" in err and "sdl3" in err and "9.9.9" not in err,
              "%s engine: refused, it has no Windows build: %s" % (label, err or found.describe()))

    print("3. a build that cannot say its backend")
    t4 = tree(tmp / "t4")
    old = Runtime(fake_linux(t4 / "build", None))
    fake_windows(t4 / "build-windows", "sdl3")
    found, err = located(project, old, env)
    check(found is None and err and "MCRF_BACKEND" in err and "configure it again" in err,
          "a running build with no MCRF_BACKEND: refused, asking to configure again: %s"
          % (err or found.describe()))
    (t4 / "build" / "CMakeCache.txt").unlink()
    found, err = located(project, old, env)
    check(found is None and err and "CMakeCache.txt" in err,
          "a running engine in a tree with no CMake cache: refused: %s" % (err or found.describe()))

    print("4. the game's web build is configured with the engine's backend")
    bindir = tmp / "bin"
    bindir.mkdir()
    record = tmp / "calls.txt"
    for tool in ("emcmake", "emmake"):
        # emcmake writes the cache cmake would (from the -D options it is given); emmake
        # records and fails, so nothing is built past the configure.
        script = bindir / tool
        script.write_text(
            "#!%s\nimport sys, re, pathlib\n"
            "open(%r, 'a').write(' '.join(sys.argv[1:]) + '\\n')\n"
            "if %r == 'emmake': sys.exit(3)\n"
            "args = sys.argv[1:]\n"
            "build = pathlib.Path(args[args.index('-B') + 1]); build.mkdir(parents=True, exist_ok=True)\n"
            "lines = ['EMSCRIPTEN:INTERNAL=1'] + ['%%s:STRING=%%s' %% tuple(a[2:].split('=', 1)) "
            "for a in args if a.startswith('-D')]\n"
            "(build / 'CMakeCache.txt').write_text('\\n'.join(lines) + '\\n')\n"
            % ("/usr/bin/env python3", str(record), tool))
        script.chmod(script.stat().st_mode | stat.S_IEXEC)
    old_path = os.environ.get("PATH", "")
    os.environ["PATH"] = str(bindir) + os.pathsep + old_path
    try:
        record.write_text("")
        try:
            project.dist_web(sdl3, tmp / "out", lambda m: None, jobs=1)
            check(False, "the stand-in emmake fails the build")
        except ProjectError as exc:
            calls = record.read_text().splitlines()
            configure = next((c for c in calls if c.startswith("cmake")), "")
            check("-DCMAKE_BUILD_TYPE=Release" in configure.split(),
                  "the web build is an optimised (Release) one (#861): " + configure)
            check("-DMCRF_BACKEND=sdl3" in configure and "MCRF_SDL" not in configure.replace("MCRF_BACKEND", ""),
                  "an SDL3 engine configures the web build with -DMCRF_BACKEND=sdl3 and nothing "
                  "else backend-specific: %s" % configure)
            check(any(c.startswith("make") for c in calls) and "emmake" in str(exc),
                  "and then builds it (the stand-in emmake's failure is reported: %s)" % exc)
        removed = Runtime(fake_linux(tree(tmp / "t7") / "build", "old"))
        try:
            project.dist_web(removed, tmp / "out", lambda m: None, jobs=1)
            check(False, "an engine of a removed backend is refused")
        except ProjectError as exc:
            check("old-backend build" in str(exc) and "no web build" in str(exc),
                  "an engine of a removed backend: refused, it has no web build: %s" % exc)
        old_engine = Runtime(fake_linux(tree(tmp / "t5") / "build", None))
        try:
            project.dist_web(old_engine, tmp / "out", lambda m: None, jobs=1)
            check(False, "an engine with no MCRF_BACKEND is refused")
        except ProjectError as exc:
            check("MCRF_BACKEND" in str(exc), "an engine that cannot say its backend: refused: %s" % exc)
        null = Runtime(fake_linux(tree(tmp / "t6") / "build-null", "null"))
        try:
            project.dist_web(null, tmp / "out", lambda m: None, jobs=1)
            check(False, "a null-backend engine is refused")
        except ProjectError as exc:
            check("null" in str(exc) and "no web build" in str(exc),
                  "a null-backend engine: refused, it has no web build: %s" % exc)
    finally:
        os.environ["PATH"] = old_path

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
