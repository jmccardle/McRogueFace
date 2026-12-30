"""Which engine a project uses (#500).

A project doesn't know where the engine's source tree is. The engine for a command is the
first of these that names one:

  1. ``--engine DIR``                          (an explicit choice; a bad one is an error)
  2. the ``MCROGUEFACE`` environment variable  (a directory, or the mcrogueface binary)
  3. ``engine`` in the project's mcrf.toml     (a directory)
  4. an exact ``engine-version`` in the project's mcrf.toml: the running engine if it is
     that version (for another platform, its source tree's build, as in 5), else that per-user
     install (none is an error)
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

Whatever chose it, the engine must satisfy the project's ``engine-version`` ("0.7.0" exactly,
or ">=0.7.0"; version.py says how versions compare, #718), or locate() raises, naming the
engine and its version, before the command does anything. A minimum chooses nothing: it only
checks. An engine whose version cannot be read does not satisfy a requirement.

A web build compiles an engine source tree: the one the engine chosen by the rules above was
built in (locate_web()). The tree must satisfy ``engine-version`` too.

The engine is read-only to projects: nothing here or in ``run``/``dist``/``deps`` writes
under it.
"""
import os
from pathlib import Path

from .errors import ProjectError
from .runtime import Runtime, cmake_cache
from . import version as versions

ENV_VAR = "MCROGUEFACE"


def user_engine_root(environ=None):
    environ = os.environ if environ is None else environ
    data = environ.get("XDG_DATA_HOME") or str(Path.home() / ".local" / "share")
    return Path(data) / "mcrogueface"


def installed_versions(root):
    """(version name, directory) of each version installed under `root`, oldest first."""
    if not root.is_dir():
        return []
    found = [(versions.key(p.name), p.name, p) for p in root.iterdir() if p.is_dir()]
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

    def __init__(self, runtime, source, detail, named=None):
        self.runtime = runtime
        self.source = source      # short name of the rule that chose it
        self.detail = detail      # what that rule looked at
        self.named = named        # an install's directory name: a version, by definition
        self.warning = None       # what check_requirement() could not rule out

    @property
    def version(self):
        """The engine's version, or None if nothing says. What the engine itself says comes
        before the name of the directory it is installed in."""
        return self.runtime.version or self.named

    def describe(self):
        return "%s (%s)" % (self.source, self.detail)


def locate(project, platform=None, flag=None, running=None, environ=None):
    """The engine for `project` on `platform` (default: the running engine's), as a
    Located. Raises ProjectError if there is none (naming every source tried) or it does not
    satisfy the project's engine-version."""
    located = select(project, platform, flag, running, environ)
    check_requirement(project, located, environ)
    return located


def locate_web(project, flag=None, running=None, environ=None):
    """The engine whose source tree `project`'s web build compiles, as a Located."""
    located = locate(project, flag=flag, running=running, environ=environ)
    root = located.runtime.source_root
    requirement = project.engine_requirement
    if root is not None and requirement is not None:   # no tree: dist_web says so
        _require(project, requirement, versions.source_version(root),
                 "the engine source tree a web build compiles, %s" % root, located, environ)
    return located


def check_requirement(project, located, environ=None):
    """Raise unless the engine chosen satisfies the project's engine-version (#718)."""
    requirement = project.engine_requirement
    if requirement is not None:
        _require(project, requirement, located.version,
                 "the engine selected", located, environ)


def _require(project, requirement, version, what, located, environ):
    if version is None:
        problem = ("cannot tell the version of %s (a build from before engines recorded it: "
                   "rebuild it)" % what)
    else:
        ok, note = requirement.satisfied_by(version)
        if ok:
            if note:
                located.warning = "%s requires engine %s: %s" % (project.config_path.name,
                                                                 requirement, note)
            return
        problem = "%s is McRogueFace %s%s" % (what, version, " (%s)" % note if note else "")
    platform = located.runtime.platform
    good = []
    for name, path in installed_versions(user_engine_root(environ)):
        binary = path / ("mcrogueface.exe" if platform == "windows" else "mcrogueface")
        if binary.is_file() and path != located.runtime.dir and requirement.satisfied_by(name)[0]:
            good.append(str(path))
    raise ProjectError("%s requires engine %s, but %s\n"
                       "  selected engine: %s\n"
                       "  selected by: %s\n"
                       "  to use another %s engine: --engine DIR or $%s, or run mcrf_project with it\n"
                       "  installed engines that would do: %s\n"
                       "  what the project needs: engine-version in %s"
                       % (project.config_path.name, requirement, problem, located.runtime.dir,
                          located.describe(), platform, ENV_VAR, ", ".join(good) or "none",
                          project.config_path))


def select(project, platform=None, flag=None, running=None, environ=None):
    """locate() without the engine-version check, for `info`, which shows the engine first."""
    environ = os.environ if environ is None else environ
    running = running or Runtime.running()
    platform = platform or running.platform
    rejected = []

    def offer(directory, source, detail, explicit=False, named=None):
        engine = Runtime(directory)  # raises ProjectError: set but not an engine
        if engine.platform != platform:
            if explicit:
                raise ProjectError("%s is a %s engine, not %s" % (engine.dir, engine.platform, platform))
            rejected.append("%s: %s is a %s engine" % (source, engine.dir, engine.platform))
            return None
        return Located(engine, source, detail, named)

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
    requirement = project.engine_requirement
    if requirement is not None and not requirement.minimum:
        pinned = requirement.version
        if running.version == pinned:
            if running.platform == platform:
                return Located(running, "running engine", "it is engine-version %s" % pinned)
            if running.source_root is not None and platform == "windows":
                return _source_tree_sibling(running, platform)
        wanted = [(n, p) for n, p in installed_versions(root) if n == pinned]
        if not wanted:
            raise ProjectError("%s wants engine %s, but the running engine is %s and there is no %s"
                               % (project.config_path.name, pinned,
                                  running.version or running.dir,
                                  root / pinned))
        for name, path in wanted:
            found = offer(path, "user install", "%s, engine-version %s" % (path, pinned), named=name)
            if found:
                return found
    else:
        if running.platform == platform:
            return Located(running, "running engine", "no --engine, $%s, or engine or exact engine-version in %s"
                           % (ENV_VAR, project.config_path.name))
        if running.source_root is not None and platform == "windows":
            return _source_tree_sibling(running, platform)
        for name, path in reversed(installed_versions(root)):  # newest first
            found = offer(path, "user install", "%s, the newest installed %s engine"
                          % (path, platform), named=name)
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

