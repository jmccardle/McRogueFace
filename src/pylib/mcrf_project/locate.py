"""Which engine a project uses (#500).

A project doesn't know where the engine's source tree is. The engine for a command is the
first of these that names one:

  1. ``--engine DIR``                          (an explicit choice; a bad one is an error)
  2. the ``MCROGUEFACE`` environment variable  (a directory, or the mcrogueface binary)
  3. ``engine`` in the project's mcrf.toml     (a directory)
  4. ``engine-version`` in the project's mcrf.toml: the running engine if it is that
     version, else that per-user install (none is an error)
  5. the engine running ``mcrf_project`` (#718). For another platform's package
     (``dist --platform windows`` on Linux) from an engine in a source tree, that tree's
     Release Windows build of the same backend as the running engine (#773: never another
     backend's Windows build). Backends are read from
     the builds' CMake caches (MCRF_BACKEND). A tree with no such build is an error naming
     the make target, never a fall-through to another backend's build or to an install
  6. a per-user install: ``$XDG_DATA_HOME/mcrogueface/<version>/`` (default
     ``~/.local/share/mcrogueface/<version>/``), the newest version. Reached only when the
     running engine is not the platform asked for: an installed engine never beats the
     one you ran, since `make run` and ``mcrogueface -m mcrf_project`` name that one.

A source that is set but wrong (no such directory, not an engine) is an error: it never
falls through to the next. A source that is a *different platform's* engine than the one
asked for (``dist --platform windows`` with a Linux ``MCROGUEFACE``) is passed over, and
listed in the error if nothing else matches. ``info`` says which one was chosen.
The engine is read-only to projects: nothing here or in ``run``/``dist``/``deps`` writes
under it.
"""
import os
import re
from pathlib import Path

from .errors import ProjectError
from .runtime import Runtime, cmake_cache

ENV_VAR = "MCROGUEFACE"
_VERSION_DIR = re.compile(r"^(\d+)\.(\d+)\.(\d+)(?:-(.+))?$")


def user_engine_root(environ=None):
    environ = os.environ if environ is None else environ
    data = environ.get("XDG_DATA_HOME") or str(Path.home() / ".local" / "share")
    return Path(data) / "mcrogueface"


def _version_key(name):
    """Sort key for an install directory name, or None if it isn't a version. A release
    sorts after its own -dev/-rc builds."""
    m = _VERSION_DIR.match(name)
    if not m:
        return None
    major, minor, patch, suffix = m.groups()
    return (int(major), int(minor), int(patch), suffix is None, suffix or "")


def installed_versions(root):
    """(version name, directory) of each version installed under `root`, oldest first."""
    if not root.is_dir():
        return []
    found = [(_version_key(p.name), p.name, p) for p in root.iterdir() if p.is_dir()]
    return [(name, path) for key, name, path in sorted(f for f in found if f[0] is not None)]


def _engine_dir(value, what):
    """The directory a user-supplied engine location means: a directory, or the binary."""
    path = Path(value).expanduser()
    if path.is_file() and path.name in ("mcrogueface", "mcrogueface.exe"):
        path = path.parent
    if not path.is_dir():
        raise ProjectError("%s names %s, which is not a directory" % (what, value))
    return path


class Located:
    """The engine chosen, and why."""

    def __init__(self, runtime, source, detail):
        self.runtime = runtime
        self.source = source      # short name of the rule that chose it
        self.detail = detail      # what that rule looked at

    def describe(self):
        return "%s (%s)" % (self.source, self.detail)


def locate(project, platform=None, flag=None, running=None, environ=None):
    """The engine for `project` on `platform` (default: the running engine's), as a
    Located. Raises ProjectError naming every source tried if there is none."""
    environ = os.environ if environ is None else environ
    running = running or Runtime.running()
    platform = platform or running.platform
    rejected = []

    def offer(directory, source, detail, explicit=False):
        engine = Runtime(directory)  # raises ProjectError: set but not an engine
        if engine.platform != platform:
            if explicit:
                raise ProjectError("%s is a %s engine, not %s" % (engine.dir, engine.platform, platform))
            rejected.append("%s: %s is a %s engine" % (source, engine.dir, engine.platform))
            return None
        return Located(engine, source, detail)

    if flag:
        found = offer(_engine_dir(flag, "--engine"), "--engine", flag, explicit=True)
        if found:
            return found

    if environ.get(ENV_VAR):
        found = offer(_engine_dir(environ[ENV_VAR], "$" + ENV_VAR), "$" + ENV_VAR, environ[ENV_VAR])
        if found:
            return found

    config = project.config
    if "engine" in config:
        found = offer(_engine_dir(config["engine"], "engine in %s" % project.config_path),
                      "engine in mcrf.toml", config["engine"])
        if found:
            return found

    root = user_engine_root(environ)
    pinned = config.get("engine-version")
    if pinned is not None:
        if running.platform == platform and running.is_running and _running_version() == pinned:
            return Located(running, "running engine", "it is engine-version %s" % pinned)
        wanted = [(n, p) for n, p in installed_versions(root) if n == pinned]
        if not wanted:
            raise ProjectError("%s wants engine %s, but the running engine is %s and there is no %s"
                               % (project.config_path.name, pinned,
                                  _running_version() if running.is_running else running.dir,
                                  root / pinned))
        for name, path in wanted:
            found = offer(path, "user install", "%s, engine-version %s" % (path, pinned))
            if found:
                return found
    else:
        if running.platform == platform:
            return Located(running, "running engine", "no --engine, $%s, or engine or engine-version in %s"
                           % (ENV_VAR, project.config_path.name))
        if running.source_root is not None and platform == "windows":
            return _source_tree_sibling(running, platform)
        for name, path in reversed(installed_versions(root)):  # newest first
            found = offer(path, "user install", "%s, the newest installed %s engine"
                          % (path, platform))
            if found:
                return found

    raise ProjectError("no %s engine found. Tried: %s. Pass --engine DIR (a %s build or an "
                       "extracted release package), set %s, or install one under %s"
                       % (platform, "; ".join(rejected) or "nothing set; the running engine is %s"
                          % running.platform, platform, ENV_VAR, root))


# The backends that have a build for another platform than native Linux (#731: the null
# backend is native Linux only). `make <platform>` builds it.
PLATFORM_BACKENDS = ("sdl3",)


def _source_tree_sibling(running, platform):
    """The running engine's source tree's Release build for `platform` with the running
    engine's backend (#773). Every build directory of the tree is looked at; which backend and
    build type each has is read from its CMake cache. None, or more than one, is an error."""
    backend = running.backend
    root = running.source_root
    if backend not in PLATFORM_BACKENDS:
        raise ProjectError("%s is a %s-backend build, which has no %s build; run this with an "
                           "engine of the %s backend, or pass --engine DIR"
                           % (running.dir, backend, platform, " or ".join(PLATFORM_BACKENDS)))
    builds = []
    binary = {"windows": "mcrogueface.exe"}[platform]
    for d in sorted(p for p in root.iterdir() if p.is_dir()):
        # A build of the engine for `platform`: its binary and the CMake cache that says how it
        # was configured (a dependency's build directory has no engine binary).
        if not ((d / binary).is_file() and (d / "CMakeCache.txt").is_file()):
            continue
        cache = cmake_cache(d)
        builds.append((d, cache.get("MCRF_BACKEND") or "unknown (configured before backends)",
                       cache.get("CMAKE_BUILD_TYPE") or "no build type"))
    matching = [d for d, b, kind in builds if b == backend and kind == "Release"]
    if len(matching) == 1:
        return Located(Runtime(matching[0]), "source tree",
                       "%s beside the running engine: Release, the %s backend, as the running "
                       "engine's" % (matching[0], backend))
    found = "; ".join("%s: %s, %s" % (d.name, b, kind) for d, b, kind in builds) or "none"
    if not matching:
        raise ProjectError("no Release %s build of the %s backend (the running engine's) in %s "
                           "(%s builds there: %s). Build one with `make %s`, or pass --engine DIR"
                           % (platform, backend, root, platform, found, platform))
    raise ProjectError("more than one Release %s build of the %s backend in %s: %s. Pass "
                       "--engine DIR to choose" % (platform, backend, root,
                                                   ", ".join(d.name for d in matching)))


def _running_version():
    import mcrfpy
    return mcrfpy.__version__
