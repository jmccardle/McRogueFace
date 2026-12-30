"""What an engine runtime is: the files a game needs next to it to run.

This is the one definition, used both for the engine's own release packages
(tools/package.sh) and for packaging games (``mcrf_project dist``), so the two can't
disagree about it again (#420: a copy of these rules frozen into every game's Makefile
kept naming Python 3.14 after the engine moved to 3.15).

A runtime is read from a built engine directory: ``build/``, ``build-windows/`` (or another
build, such as ``build-null/``) in a source tree, or an extracted release package.
Everything version-dependent (the Python version, the extension-module directory, which
libraries ship and under which names) is read from that directory, never written down here:
the libraries a package ships are the dynamic-linking closure of the engine binary, read
from its ELF or PE headers, that resolves inside the engine directory (#731).
"""
import fnmatch
import json
import os
import re
import shutil
import struct
import sys
import tarfile
import zipfile
from pathlib import Path

from .errors import ProjectError
from . import version as versions

# Left out of the stdlib a package ships. (ensurepip stays: its bundled pip wheel is the pip
# `mcrf_project deps` runs, #499.)
STDLIB_EXCLUDED_DIRS = ("test", "tests", "idlelib", "tkinter", "turtledemo", "pydoc_data",
                        "lib2to3", "_pyrepl", "__pycache__")
STDLIB_EXCLUDED_FILES = ("*.pyc", "*.pyo", "test_*.py", "*_test.py")
# Left out of the extension modules (Linux).
# (_tkinter: the tkinter package is excluded above, and its Tcl/Tk libraries are not shipped.)
EXTENSION_EXCLUDED = ("*test*", "xxlimited*", "_ctypes_test*", "_xxtestfuzz*", "_tkinter*")

# Rendered API docs bundled into the engine's own packages: (source in the engine source
# tree, destination under <package>/docs).
RELEASE_DOCS = (
    ("docs/API_REFERENCE_DYNAMIC.md", "API_REFERENCE_DYNAMIC.md"),
    ("docs/api_reference_dynamic.html", "api_reference_dynamic.html"),
    ("docs/mcrfpy.3", "mcrfpy.3"),
    ("stubs/mcrfpy.pyi", "mcrfpy.pyi"),
    ("docs/generated/api_full.json", "generated/api_full.json"),
    ("api/manifest.json", "manifest.json"),
)

RUN_SH = """#!/bin/bash
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
export LD_LIBRARY_PATH="$SCRIPT_DIR/lib:$LD_LIBRARY_PATH"
exec "$SCRIPT_DIR/mcrogueface" "$@"
"""

PLATFORM_TITLES = {"linux": "Linux", "windows": "Windows"}

# License notices: every package carries them at its root, engine release and game alike,
# because a game ships the engine. They are taken from the engine directory, where the build
# puts them beside the binary (CMakeLists.txt, mcrf_notices) and where an extracted package
# has them, so `mcrf_project dist` from a release engine finds them too. Windows adds
# python.org's own notice for its embeddable CPython build (the Microsoft runtime terms and
# the libraries that build bundles).
NOTICES = ("LICENSE.md", "THIRD_PARTY_LICENSES.md")
PLATFORM_NOTICES = {"linux": NOTICES, "windows": NOTICES + ("PYTHON-LICENSE.txt",),
                    "web": NOTICES}


def copy_notices(src_dir, dest, platform):
    """Copy the license notices for `platform` from `src_dir` to `dest`; a missing one is an
    error, never a package without it."""
    names = PLATFORM_NOTICES[platform]
    missing = [n for n in names if not (Path(src_dir) / n).is_file()]
    if missing:
        raise ProjectError("%s has no %s: the build puts the license notices beside the engine; "
                           "rebuild it (make, make windows or the web build) and package again"
                           % (src_dir, ", ".join(missing)))
    for name in names:
        shutil.copy2(Path(src_dir) / name, Path(dest) / name)


def elf_needed(path):
    """The DT_NEEDED names of a 64-bit little-endian ELF shared object, in order.

    Read here, not with readelf: this runs on end-user machines under the engine's own
    Python, in `mcrf_project dist`.
    """
    data = Path(path).read_bytes()
    try:
        return _elf_needed(path, data)
    except (struct.error, ValueError, IndexError) as e:
        raise ProjectError("%s is a truncated or corrupt ELF file (%s)" % (path, e))


def _elf_needed(path, data):
    if data[:4] != b"\x7fELF" or data[4] != 2 or data[5] != 1:
        raise ProjectError("%s is not a 64-bit little-endian ELF file" % path)
    phoff, = struct.unpack_from("<Q", data, 0x20)
    phentsize, phnum = struct.unpack_from("<HH", data, 0x36)
    loads, dynamic = [], None
    for i in range(phnum):
        p_type, _, p_offset, p_vaddr, _, p_filesz, _, _ = struct.unpack_from(
            "<IIQQQQQQ", data, phoff + i * phentsize)
        if p_type == 1:      # PT_LOAD
            loads.append((p_vaddr, p_offset, p_filesz))
        elif p_type == 2:    # PT_DYNAMIC
            dynamic = (p_offset, p_filesz)
    if dynamic is None:
        raise ProjectError("%s has no dynamic section" % path)

    needed, strtab = [], None
    for off in range(dynamic[0], dynamic[0] + dynamic[1], 16):
        tag, val = struct.unpack_from("<qQ", data, off)
        if tag == 0:         # DT_NULL
            break
        if tag == 1:         # DT_NEEDED: offset into the string table
            needed.append(val)
        elif tag == 5:       # DT_STRTAB: a virtual address
            strtab = val
    if strtab is None:
        raise ProjectError("%s has no string table" % path)
    for vaddr, offset, size in loads:
        if vaddr <= strtab < vaddr + size:
            base = offset + strtab - vaddr
            break
    else:
        raise ProjectError("%s: string table is outside every loadable segment" % path)
    return [data[base + n:data.index(b"\0", base + n)].decode() for n in needed]


def pe_imports(path):
    """The DLL names a PE image (exe, dll, pyd) imports, delay-loaded ones included, in order.

    The Windows twin of elf_needed(), for the same reason: `mcrf_project dist` runs this on
    end-user machines, where there is no objdump.
    """
    data = Path(path).read_bytes()
    try:
        return _pe_imports(path, data)
    except (struct.error, ValueError, IndexError) as e:
        raise ProjectError("%s is a truncated or corrupt PE file (%s)" % (path, e))


def _pe_imports(path, data):
    if data[:2] != b"MZ":
        raise ProjectError("%s is not a PE file" % path)
    pe, = struct.unpack_from("<I", data, 0x3C)
    if data[pe:pe + 4] != b"PE\0\0":
        raise ProjectError("%s is not a PE file" % path)
    nsections, = struct.unpack_from("<H", data, pe + 6)
    opt_size, = struct.unpack_from("<H", data, pe + 20)
    opt = pe + 24
    magic, = struct.unpack_from("<H", data, opt)
    if magic == 0x20B:       # PE32+
        dirs = opt + 112
    elif magic == 0x10B:     # PE32
        dirs = opt + 96
    else:
        raise ProjectError("%s has an unknown optional-header magic %#x" % (path, magic))
    sections = [struct.unpack_from("<III", data, opt + opt_size + i * 40 + 12)
                for i in range(nsections)]   # VirtualAddress, SizeOfRawData, PointerToRawData

    def offset(rva):
        for vaddr, size, raw in sections:
            if vaddr <= rva < vaddr + size:
                return raw + rva - vaddr
        raise ProjectError("%s: RVA %#x is outside every section" % (path, rva))

    def name_at(rva):
        o = offset(rva)
        return data[o:data.index(b"\0", o)].decode("ascii")

    names = []
    # (data directory, descriptor size, offset of the DLL-name RVA in a descriptor)
    for index, size, name_field in ((1, 20, 12), (13, 32, 4)):   # imports, delay imports
        rva, length = struct.unpack_from("<II", data, dirs + index * 8)
        if not rva or not length:
            continue
        o = offset(rva)
        while True:
            descriptor = data[o:o + size]
            if len(descriptor) < size:
                raise ProjectError("%s: import table runs past the end of the file" % path)
            if descriptor == bytes(size):
                break
            names.append(name_at(struct.unpack_from("<I", descriptor, name_field)[0]))
            o += size
    return names


def _one(paths, what, where):
    """The single match in `paths`, or a ProjectError naming what was found."""
    paths = sorted(paths)
    if len(paths) == 1:
        return paths[0]
    if not paths:
        raise ProjectError("no %s in %s" % (what, where))
    raise ProjectError("more than one %s in %s: %s"
                       % (what, where, ", ".join(p.name for p in paths)))


# #730: a build configured with -DMCRF_TEST_HOOKS=ON carries the testing module of this name
# (src/testhooks/TestHooks.h: keep the two in step). No package may: the module drives engine
# internals for tests. The binary itself is the evidence, so nothing can go stale: the name is
# compiled in only with the hooks (it is the module's entry in the builtin-module table).
TEST_HOOKS_MODULE = "_mcrf_testhooks"


def has_test_hooks(binary):
    """True if the engine binary (or web build's .wasm) was built with the test hooks."""
    needle = TEST_HOOKS_MODULE.encode("ascii")
    keep = len(needle) - 1
    tail = b""
    with open(binary, "rb") as f:
        while True:
            chunk = f.read(1 << 20)
            if not chunk:
                return False
            if needle in tail + chunk:
                return True
            tail = chunk[-keep:]


def check_no_test_hooks(binary):
    """Refuse to package a build that has the test hooks (#730)."""
    if has_test_hooks(binary):
        raise ProjectError("%s was built with the test hooks (MCRF_TEST_HOOKS=ON: %s module); "
                           "packages are made from a Release build such as build/"
                           % (binary, TEST_HOOKS_MODULE))


class Runtime:
    """A built engine directory, Linux or Windows."""

    def __init__(self, engine_dir):
        self.dir = Path(engine_dir).resolve()
        if (self.dir / "mcrogueface.exe").is_file():
            self.platform = "windows"
            self.exe = self.dir / "mcrogueface.exe"
        elif (self.dir / "mcrogueface").is_file():
            self.platform = "linux"
            self.exe = self.dir / "mcrogueface"
        else:
            raise ProjectError("%s is not an engine directory (no mcrogueface binary)" % self.dir)
        self.python_version = self._python_version()

    @classmethod
    def running(cls):
        """The engine running this code."""
        return cls(Path(sys.executable).resolve().parent)

    @property
    def title(self):
        return PLATFORM_TITLES[self.platform]

    @property
    def is_running(self):
        return self.dir == Path(sys.executable).resolve().parent

    @property
    def version(self):
        """The engine's version (#718), from the engine itself: the running one's
        mcrfpy.__version__, else what is compiled into the binary, else (releases older than
        that) the API manifest a release carries. None if none of them says: never a guess
        from a directory name or a source tree, which may have moved on since the build."""
        if self.is_running:
            import mcrfpy
            return mcrfpy.__version__
        return versions.binary_version(self.exe) or versions.release_version(self.dir)

    @property
    def backend(self):
        """The backend this build was configured with (#731, #773): MCRF_BACKEND in its CMake
        cache (sdl3 or null), read, never assumed. Only a build has one: an extracted
        package has no CMakeCache.txt, and asking it is an error."""
        cache = cmake_cache(self.dir)
        backend = cache.get("MCRF_BACKEND")
        if not backend:
            raise ProjectError("%s's CMakeCache.txt has no MCRF_BACKEND: it was configured before "
                               "backends could be chosen; configure it again (make)" % self.dir)
        return backend

    @property
    def source_root(self):
        """The engine source tree this was built in, or None for a release package."""
        root = self.dir.parent
        return root if (root / "CMakeLists.txt").is_file() and (root / "src").is_dir() else None

    def _python_version(self):
        # The running interpreter is the authority for itself. A dev build's lib/ can hold
        # stale libraries for an older Python, so its files aren't.
        if self.is_running:
            return "%d.%d" % sys.version_info[:2]
        if self.platform == "linux":
            # A variant build's lib/ holds the plain libpython3.X too (it is overlaid on
            # __lib/), so a tagged libpython3.X{d,t,td} is the one the binary links.
            tags = self._libpython_tags()
            versions = sorted({version for version, flags in tags if flags}) or \
                [version for version, flags in tags]
            if len(versions) != 1:
                _one([self.dir / "lib" / ("libpython%s.so.1.0" % v) for v in versions],
                     "libpython", self.dir / "lib")
            return versions[0]
        dll = _one((p for p in self.dir.glob("python3*.dll") if p.name != "python3.dll"),
                   "python3X.dll", self.dir)
        digits = dll.stem[len("python"):]
        return "%s.%s" % (digits[0], digits[1:])

    @property
    def python_nodot(self):
        return self.python_version.replace(".", "")

    def _python_abiflags(self):
        """'' for a Release engine; 'd', 't' or 'td' for a debug, free-threaded or TSan one."""
        if self.is_running:
            return sys.abiflags
        if self.platform == "linux":
            flags = sorted({flags for version, flags in self._libpython_tags() if flags})
            if len(flags) > 1:
                raise ProjectError("%s has libpython for more than one ABI (%s)"
                                   % (self.dir / "lib", ", ".join(flags)))
            return flags[0] if flags else ""
        return ""

    def _libpython_tags(self):
        """(version, abiflags) of each libpython3.X{flags}.so.1.0 in lib/."""
        tags = []
        for p in (self.dir / "lib").glob("libpython3.*.so.1.0"):
            name = p.name[len("libpython"):-len(".so.1.0")]
            version = name.rstrip("dt")
            tags.append((version, name[len(version):]))
        return tags

    # --- staging ---------------------------------------------------------------------

    def stage(self, dest):
        """Copy the runtime (no game content) into the directory `dest`."""
        # #457: a debug/free-threaded/sanitizer engine links libpython3.Xd/t/td and its
        # ABI-tagged extension modules; nobody ships one, so refuse rather than build a
        # package that can't start.
        flags = self._python_abiflags()
        if flags:
            raise ProjectError("%s is a Python %s%s build (debug, free-threaded or sanitizer); "
                               "packages are made from a Release build such as build/"
                               % (self.dir, self.python_version, flags))
        check_no_test_hooks(self.exe)
        dest = Path(dest)
        dest.mkdir(parents=True, exist_ok=True)
        copy_notices(self.dir, dest, self.platform)
        if self.platform == "linux":
            self._stage_linux(dest)
        else:
            self._stage_windows(dest)

    def extension_dir(self):
        """lib/Python/lib.linux-<machine>-3.X: the Linux extension modules."""
        lib = self.dir / "lib"
        return _one((lib / "Python").glob("lib.linux-*-%s" % self.python_version),
                    "extension-module directory", lib / "Python")

    def linux_libraries(self):
        """{name: path in lib/} of the shared libraries the Linux package ships.

        What the engine binary and the extension modules need, transitively, and is found in
        lib/ under the name their DT_NEEDED records; a name not found there is the host's
        (glibc, X11, GL, FreeType, OpenSSL, ...: README.md lists them). The same rule as
        windows_dlls(), so one definition packages every backend: no library name is written
        down here, and whatever a backend links (SDL3 and SDL3_mixer) ships because the binary
        names it. lib/ is a copy of __lib/, which may hold other libraries; only the closure
        ships. Libraries a
        library opens with dlopen are not in it: SDL's window-system and audio libraries are
        the host's, and the clean-distro gate (tools/smoke_package.py) proves README.md's list.
        """
        lib = self.dir / "lib"
        shipped = {}
        todo = [self.exe] + sorted(p for p in self.extension_dir().iterdir()
                                   if p.is_file() and re.search(r"\.so(\.|$)", p.name)
                                   and not any(fnmatch.fnmatch(p.name, pat)
                                               for pat in EXTENSION_EXCLUDED))
        seen = set()
        while todo:
            image = todo.pop()
            if image in seen:
                continue
            seen.add(image)
            for name in elf_needed(image):
                if name in shipped or not (lib / name).exists():
                    continue
                shipped[name] = lib / name
                todo.append(lib / name)
        return dict(sorted(shipped.items()))

    def _stage_linux(self, dest):
        out_lib = dest / "lib"
        out_lib.mkdir(exist_ok=True)
        shutil.copy2(self.exe, dest / "mcrogueface")

        # Each library under the name its DT_NEEDED records, and only that name: the loader
        # asks for nothing else (copy2 follows links, so the real object ships).
        for name, path in self.linux_libraries().items():
            shutil.copy2(path, out_lib / name)

        ext = self.extension_dir()
        out_ext = out_lib / "Python" / ext.name
        out_ext.mkdir(parents=True)
        # Everything in the directory but bytecode and the excluded test modules: the
        # extension modules, and the build-config files `sysconfig` imports from here
        # (_sysconfigdata_*.py and its _sysconfig_vars_*.json, #498).
        for item in sorted(ext.iterdir()):
            if not item.is_file() or item.suffix in (".pyc", ".pyo"):
                continue
            if not any(fnmatch.fnmatch(item.name, pat) for pat in EXTENSION_EXCLUDED):
                shutil.copy2(item, out_ext / item.name)

        self._stage_stdlib(dest)
        run_sh = dest / "run.sh"
        run_sh.write_text(RUN_SH)
        run_sh.chmod(0o755)

    def windows_dlls(self):
        """The DLLs beside mcrogueface.exe that the package ships, as paths in self.dir.

        What the engine and its extension modules import, transitively, and is found here:
        the build directory is merged into, never cleared, so a DLL an older dependency
        put there stays, and a glob shipped it (#675). A name not found here is a Windows
        system DLL. python3.dll is the one DLL nothing here imports: it is the stable-ABI
        forwarder that abi3 extensions a game installs link against.
        """
        dlls = self.dir / "lib" / "Python" / "DLLs"
        if not dlls.is_dir():
            raise ProjectError("%s is missing: socket, ssl, asyncio and ctypes would not import"
                               % dlls)
        here = {p.name.lower(): p for p in self.dir.glob("*.dll")}   # Windows ignores case
        beside_pyds = {p.name.lower() for p in dlls.iterdir()}
        if "python3.dll" not in here:
            raise ProjectError("no python3.dll in %s" % self.dir)
        shipped = {"python3.dll": here["python3.dll"]}
        # A .pyd's own directory is searched first (it is loaded with an altered search
        # path), so what lib/Python/DLLs holds is taken from there.
        todo = [(self.exe, set())] + [(p, beside_pyds) for p in sorted(dlls.glob("*.pyd"))]
        todo.append((here["python3.dll"], set()))
        seen = set()
        while todo:
            image, local = todo.pop()
            if image in seen:
                continue
            seen.add(image)
            for name in pe_imports(image):
                name = name.lower()
                if name in local or name not in here:
                    continue
                shipped[name] = here[name]
                todo.append((here[name], set()))
        return sorted(shipped.values())

    def _stage_windows(self, dest):
        shutil.copy2(self.exe, dest / "mcrogueface.exe")
        for dll in self.windows_dlls():
            shutil.copy2(dll, dest / dll.name)
        self._stage_stdlib(dest)
        shutil.copytree(self.dir / "lib" / "Python" / "DLLs", dest / "lib" / "Python" / "DLLs")
        # No python3NN.zip: the build directory has one (bytecode of the whole stdlib, 4.7 MB),
        # but the engine sets module_search_paths itself (McRFPy_API.cpp), which skips
        # python3NN._pth, so nothing ever reads it and lib/Python/Lib above is the stdlib.

    def _stage_stdlib(self, dest):
        src = self.dir / "lib" / "Python" / "Lib"
        if not src.is_dir():
            raise ProjectError("no Python stdlib at %s" % src)

        def ignore(directory, names):
            skip = set()
            for name in names:
                if os.path.isdir(os.path.join(directory, name)):
                    if name in STDLIB_EXCLUDED_DIRS:
                        skip.add(name)
                elif any(fnmatch.fnmatch(name, pat) for pat in STDLIB_EXCLUDED_FILES):
                    skip.add(name)
            return skip

        shutil.copytree(src, dest / "lib" / "Python" / "Lib", ignore=ignore)


# --- content and archives -------------------------------------------------------------

# The engine's own assets (#717): one list in the source tree, read by the build
# (cmake/EngineAssets.cmake) and here. Paths are relative to assets/.
ENGINE_ASSETS_LIST = "cmake/engine_assets.txt"


# The copy of that list the build leaves beside the binary (cmake/EngineAssets.cmake writes it
# with the files it copied), so a build can be checked wherever its directory is.
BUILD_ASSETS_MANIFEST = "engine_assets.txt"


def parse_asset_list(path):
    """The asset paths a list file names, in its order. One path per line, relative to
    assets/; blank lines and lines starting with # are skipped. The rules are those of
    cmake/EngineAssets.cmake, and as strict: forward slashes only, no absolute path, no
    empty, `.` or `..` component (so no `./x`, `a//b` or trailing slash), nothing twice."""
    path = Path(path)
    try:
        lines = path.read_text(encoding="utf-8").splitlines()
    except OSError as exc:
        raise ProjectError("cannot read the engine asset list %s: %s" % (path, exc))
    listed = []
    for number, line in enumerate(lines, 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        where = "%s:%d: '%s'" % (path, number, line)
        if "\\" in line:
            raise ProjectError("%s has a backslash: asset paths use forward slashes" % where)
        if line.startswith("/") or re.match(r"[A-Za-z]:", line):
            raise ProjectError("%s is absolute: asset paths are relative to assets/" % where)
        if any(part in ("", ".", "..") for part in line.split("/")):
            raise ProjectError("%s has an empty, '.' or '..' component: write the plain path "
                               "from assets/ to the file" % where)
        if line in listed:
            raise ProjectError("%s is listed twice" % where)
        listed.append(line)
    if not listed:
        raise ProjectError("%s lists no assets" % path)
    return listed


def engine_assets(source_root):
    """The asset paths cmake/engine_assets.txt lists, in its order."""
    return parse_asset_list(Path(source_root) / ENGINE_ASSETS_LIST)


def check_engine_assets(engine):
    """An engine build's assets/ must hold exactly the engine's asset list before it is
    packaged. The build writes the list it copied beside the binary (BUILD_ASSETS_MANIFEST)
    and replaces assets/ with those files on every build, so the comparison needs no source
    tree and is never skipped: a difference means assets/ was changed by hand; no manifest
    means the directory is not an engine build made since the list existed. Where the source
    tree is known, the manifest must also equal its list (a build older than an edit)."""
    manifest = engine.dir / BUILD_ASSETS_MANIFEST
    if not manifest.is_file():
        raise ProjectError("%s has no %s: package-engine packages an engine build, and the build "
                           "writes that file with the assets it copied; rebuild the engine "
                           "(make) and package again" % (engine.dir, BUILD_ASSETS_MANIFEST))
    listed = parse_asset_list(manifest)
    problems = []
    root = engine.source_root
    if root is not None:
        source = engine_assets(root)
        if sorted(source) != sorted(listed):
            problems += ["the build copied a different list than %s (only built: %s; only "
                         "listed: %s)" % (root / ENGINE_ASSETS_LIST,
                                          sorted(set(listed) - set(source)),
                                          sorted(set(source) - set(listed)))]
    assets = engine.dir / "assets"
    have = {p.relative_to(assets).as_posix() for p in assets.rglob("*")
            if p.is_file() or p.is_symlink()}
    problems += ["not built: assets/%s" % n for n in sorted(set(listed) - have)]
    problems += ["not in %s: assets/%s" % (ENGINE_ASSETS_LIST, n) for n in sorted(have - set(listed))]
    if problems:
        raise ProjectError("%s/assets is not the engine's asset list (%s); rebuild the engine "
                           "(make) and package again:\n  %s"
                           % (engine.dir, manifest, "\n  ".join(problems)))


def copy_content(dest, assets, scripts):
    """Copy a game's assets/ and scripts/ into a staged package."""
    dest = Path(dest)
    ignore = shutil.ignore_patterns("__pycache__", "*.pyc")
    for name, src in (("assets", assets), ("scripts", scripts)):
        if src is not None:
            shutil.copytree(src, dest / name, ignore=ignore)


def copy_release_docs(dest, source_root):
    """Bundle the rendered API docs. Returns the ones that were missing."""
    missing = []
    for src, dst in RELEASE_DOCS:
        path = Path(source_root) / src
        if not path.is_file():
            missing.append(src)
            continue
        out = Path(dest) / "docs" / dst
        out.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(path, out)
    return missing


def archive(staged, platform):
    """Archive the staged directory beside itself (tar.gz for Linux, zip for Windows),
    remove the directory, and return the archive's path."""
    staged = Path(staged)
    if platform == "linux":
        out = staged.with_name(staged.name + ".tar.gz")
        with tarfile.open(out, "w:gz") as tar:
            tar.add(staged, arcname=staged.name)
    else:
        out = staged.with_name(staged.name + ".zip")
        with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as zf:
            for path in sorted(staged.rglob("*")):
                zf.write(path, Path(staged.name) / path.relative_to(staged))
    shutil.rmtree(staged)
    return out


# --- web -----------------------------------------------------------------------------

# A web build's runtime, beside the page that loads it. Emscripten names them after the
# target; the page refers to the others by these names, so they ship unrenamed.
WEB_RUNTIME = ("mcrogueface.js", "mcrogueface.wasm", "mcrogueface.data")
WEB_PAGE = "mcrogueface.html"


def cmake_cache(build):
    cache = Path(build) / "CMakeCache.txt"
    if not cache.is_file():
        raise ProjectError("%s is not a CMake build directory (no CMakeCache.txt)" % build)
    values = {}
    for line in cache.read_text(errors="replace").splitlines():
        if ":" in line and "=" in line and not line.startswith(("#", "//")):
            key, _, value = line.partition("=")
            values[key.split(":", 1)[0]] = value
    return values


def web_archive(build, out):
    """THE definition of a web package (#474), for the engine's release zip and for games
    (``mcrf_project dist --platform web``) alike: a flat zip holding index.html (the
    build's page), its runtime files and the license notices. Flat, with index.html at the
    root, is what itch.io, static hosting and a folder URL all serve; the notices beside it
    are plain files those hosts serve or ignore. Returns the zip's path.

    Only a game-shell web build qualifies: the dev/playground shell carries the REPL
    code panel, which the 0.2.8 WASM zip shipped by mistake. A web build is one configured
    with emcmake (CMake's EMSCRIPTEN): the SDL3 backend (#731)."""
    build, out = Path(build), Path(out)
    cache = cmake_cache(build)
    if cache.get("EMSCRIPTEN", "") != "1":
        raise ProjectError("%s is not a web build (not configured with emcmake: CMake's "
                           "EMSCRIPTEN is not set)" % build)
    if cache.get("MCRF_GAME_SHELL", "").upper() not in ("ON", "TRUE", "1", "YES"):
        raise ProjectError("%s uses the dev shell, with the REPL panel (MCRF_GAME_SHELL is off); "
                           "package a game-shell build such as build-wasm-game (make wasm-game)"
                           % build)
    missing = [n for n in (WEB_PAGE,) + WEB_RUNTIME + PLATFORM_NOTICES["web"]
               if not (build / n).is_file()]
    if missing:
        raise ProjectError("%s is missing %s: build it first" % (build, ", ".join(missing)))
    check_no_test_hooks(build / "mcrogueface.wasm")
    out.parent.mkdir(parents=True, exist_ok=True)
    tmp = out.with_name(out.name + ".partial")
    with zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED) as zf:
        zf.write(build / WEB_PAGE, "index.html")
        for name in WEB_RUNTIME + PLATFORM_NOTICES["web"]:
            zf.write(build / name, name)
    tmp.replace(out)
    return out


# A game package (`dist`, never an engine package: that is a developer's engine) marks
# itself with this file beside the binary. The engine does not read it (#505: it reads no
# VIRTUAL_ENV either); it tells tools a directory is a game package.
GAME_MARKER = "mcrf-game.json"


def mark_game(dest, name, version):
    (Path(dest) / GAME_MARKER).write_text(json.dumps({"game": name, "version": version}) + "\n")


def fresh_dir(path):
    path = Path(path)
    if path.exists():
        shutil.rmtree(path)
    path.mkdir(parents=True)
    return path
