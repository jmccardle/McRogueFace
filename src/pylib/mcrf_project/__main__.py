"""mcrogueface -m mcrf_project <command> ...   (see --help)"""
import argparse
import sys
from pathlib import Path

from .errors import ProjectError
from . import deps
from .locate import check_requirement, locate, locate_web, select
from .project import Project
from .runtime import Runtime, archive, check_engine_assets, copy_content, copy_release_docs, fresh_dir, web_archive


ENGINE_HELP = ("engine directory to use. Default: $MCROGUEFACE, then engine or an exact "
               "engine-version in mcrf.toml, then this engine; for another platform, the build "
               "for it in this engine's source tree, or the newest "
               "~/.local/share/mcrogueface/<version>/ of that platform. It must satisfy "
               "engine-version in mcrf.toml. A web build compiles the engine's source tree")


def log(message):
    print("[mcrf] " + message, flush=True)


def log_engine(located):
    log("engine: %s" % located.describe())
    if located.warning:
        log("WARNING: " + located.warning)
    return located.runtime


def cmd_init(args):
    project = Project(args.directory)
    log("project: %s" % project.dir)
    project.init(Runtime.running(), log)
    log("ready: cd %s, then `make run` or `%s -m mcrf_project run`"
        % (project.dir.resolve(), sys.executable))  # absolute: valid from any cwd (#518)


def cmd_run(args):
    project = Project(args.project)
    engine = log_engine(locate(project, flag=args.engine))
    return project.run(engine, args.engine_args)


def cmd_deps(args):
    project = Project(args.project)
    engine = log_engine(locate(project, flag=args.engine))
    log("installed %s" % deps.install(project, engine, log))


def cmd_dist(args):
    project = Project(args.project)
    platforms = args.platform or [Runtime.running().platform]
    if args.engine and len(platforms) > 1:
        raise ProjectError("--engine names one engine; package one --platform at a time with it")
    # Every engine is chosen and checked before the first package is made (#718).
    engines = [(platform, locate_web(project, flag=args.engine) if platform == "web"
                else locate(project, platform, flag=args.engine)) for platform in platforms]
    out = Path(args.out) if args.out else project.dir / "dist"
    out.mkdir(parents=True, exist_ok=True)
    for platform, located in engines:
        engine = log_engine(located)
        path = (project.dist_web if platform == "web" else project.dist)(engine, out, log)
        log("created %s" % path)


def cmd_info(args):
    project = Project(args.project)
    located = select(project, flag=args.engine)
    engine = located.runtime
    print("Engine:  McRogueFace %s (%s) at %s"
          % (located.version or "(unknown version)", engine.title, engine.dir))
    print("Python:  %s" % (sys.version.split()[0] if engine.is_running else engine.python_version))
    print("Chosen:  %s" % located.describe())
    print("Needs:   %s" % (project.engine_requirement or "any engine (no engine-version in mcrf.toml)"))
    check_requirement(project, located)
    if located.warning:
        print("WARNING: %s" % located.warning)
    if engine.source_root:
        print("Source:  %s" % engine.source_root)
    if (project.scripts / "game.py").is_file():
        print("Project: %s %s at %s" % (project.name, project.version, project.dir))
    else:
        print("Project: none at %s" % project.dir)


def cmd_package_engine(args):
    """The engine's own release package: its runtime, demo content and API docs."""
    engine = Runtime(args.engine) if args.engine else Runtime.running()
    check_engine_assets(engine)   # exactly cmake/engine_assets.txt, or no package (#717)
    name = "McRogueFace-%s-%s" % (args.version, engine.title)
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    staged = fresh_dir(out / name)
    log("packaging %s from %s" % (name, engine.dir))
    engine.stage(staged)
    copy_content(staged,
                 engine.dir / "assets" if (engine.dir / "assets").is_dir() else None,
                 engine.dir / "scripts" if (engine.dir / "scripts").is_dir() else None)
    docs_root = Path(args.docs_from) if args.docs_from else engine.source_root
    if docs_root is None:
        raise ProjectError("no source tree to take the API docs from: pass --docs-from DIR")
    for missing in copy_release_docs(staged, docs_root):
        # Rendered docs are generated, not committed; say what didn't ship.
        log("WARNING: release doc missing, NOT bundled: %s "
            "(run tools/generate_all_docs.sh and regenerate the manifest)" % missing)
    log("created %s" % archive(staged, engine.platform))


def cmd_package_web(args):
    """The engine's own release web package, from a game-shell web build (make wasm-game)."""
    out = Path(args.out) / ("McRogueFace-%s-WASM.zip" % args.version)
    log("packaging %s from %s" % (out.name, Path(args.build).resolve()))
    log("created %s" % web_archive(args.build, out))


def main(argv=None):
    parser = argparse.ArgumentParser(
        prog="mcrogueface -m mcrf_project",
        description="Create, run and package McRogueFace games with this engine.")
    sub = parser.add_subparsers(dest="command", required=True)

    p = sub.add_parser("init", help="create a game project, or update an existing one")
    p.add_argument("directory", nargs="?", default=".", help="project directory (default: .)")
    p.set_defaults(func=cmd_init)

    p = sub.add_parser("run", help="run the game")
    p.add_argument("--project", default=".", help="project directory (default: .)")
    p.add_argument("--engine", help=ENGINE_HELP)
    p.add_argument("engine_args", nargs=argparse.REMAINDER,
                   help="arguments for the engine (after --), e.g. -- --headless")
    p.set_defaults(func=cmd_run)

    p = sub.add_parser("deps", help="install the project's requirements (mcrf.toml) into a .venv/ virtualenv")
    p.add_argument("--project", default=".", help="project directory (default: .)")
    p.add_argument("--engine", help=ENGINE_HELP)
    p.set_defaults(func=cmd_deps)

    p = sub.add_parser("dist", help="package the game")
    p.add_argument("--project", default=".", help="project directory (default: .)")
    p.add_argument("--platform", action="append", choices=("linux", "windows", "web"),
                   help="repeatable; default: this engine's platform")
    p.add_argument("--engine", help=ENGINE_HELP)
    p.add_argument("--out", help="output directory (default: <project>/dist)")
    p.set_defaults(func=cmd_dist)

    p = sub.add_parser("info", help="show the engine and project, and why that engine")
    p.add_argument("--project", default=".", help="project directory (default: .)")
    p.add_argument("--engine", help=ENGINE_HELP)
    p.set_defaults(func=cmd_info)

    p = sub.add_parser("package-engine", help="build an engine release package (tools/package.sh)")
    p.add_argument("--engine", help="engine directory (default: this engine)")
    p.add_argument("--version", required=True)
    p.add_argument("--out", required=True, help="output directory")
    p.add_argument("--docs-from", help="engine source tree holding the rendered docs "
                                       "(default: the engine's own)")
    p.set_defaults(func=cmd_package_engine)

    p = sub.add_parser("package-web", help="build the engine's release web zip from a web build")
    p.add_argument("--build", required=True, help="game-shell web build directory (build-wasm-game)")
    p.add_argument("--version", required=True)
    p.add_argument("--out", required=True, help="output directory")
    p.set_defaults(func=cmd_package_web)

    args = parser.parse_args(argv)
    if getattr(args, "engine_args", None) and args.engine_args[0] == "--":
        args.engine_args = args.engine_args[1:]
    try:
        return args.func(args) or 0
    except ProjectError as exc:
        print("mcrf_project: %s" % exc, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
