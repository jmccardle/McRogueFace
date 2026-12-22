# Building McRogueFace from Source

From a fresh clone on Debian/Ubuntu:

```bash
git clone <repository-url> McRogueFace && cd McRogueFace
# Toolchain
sudo apt install build-essential cmake git rsync xvfb curl xz-utils
# X11, GL and FreeType (SDL's X11 and GL drivers, the engine's text)
sudo apt install libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev \
    libxss-dev libxinerama-dev libxkbcommon-dev libxtst-dev libudev-dev \
    libgl-dev libegl-dev libfreetype-dev
# Wayland (SDL's Wayland driver)
sudo apt install libwayland-dev wayland-protocols libdecor-0-dev libdbus-1-dev
# Audio (SDL's ALSA, PulseAudio and PipeWire drivers)
sudo apt install libasound2-dev libpulse-dev libpipewire-0.3-dev libspa-0.2-dev
# CPython's optional modules
sudo apt install zlib1g-dev libssl-dev libffi-dev liblzma-dev libbz2-dev libreadline-dev \
    libncurses-dev libgdbm-dev libsqlite3-dev uuid-dev libzstd-dev
make deps        # SDL3, SDL3_mixer, libtcod-headless, CPython -> __lib/; libghostty-vt -> __lib_static/  (~3-5 min, +~8 min first time)
make             # McRogueFace -> build/mcrogueface
```

The last `apt install` (from `zlib1g-dev`) is CPython's optional-module dependencies. `build_python.sh` fails,
naming the module and its package, if any is missing (the list is
`tools/cpython_required_modules.tsv`). The WebAssembly deps build
(`tools/build_deps_wasm.sh`) also needs the native build-python to have `ssl`: CPython's
`Tools/wasm/emscripten` downloads libffi over https with it.

No submodule commands are needed: `make deps` shallow-initialises the ones it
uses. Submodule URLs are HTTPS, so no GitHub SSH key is required (to push over
SSH: `git config --global url."git@github.com:".pushInsteadOf "https://github.com/"`).

SDL 3 and SDL_mixer 3 are built from the `modules/SDL` and `modules/SDL_mixer` submodules,
pinned to release tags (`tools/sdl3_common.sh`). SDL loads the window-system and audio libraries
itself at run time, so a missing header would silently leave a driver out; `build_deps.sh`
checks SDL's generated `SDL_build_config.h` for the drivers the engine promises (X11 with
XInput2/Xcursor/Xrandr/Xfixes, Wayland, GLX/EGL, ALSA, PulseAudio, PipeWire) and fails naming
the missing `-dev` package. (`libudev-dev` is not among the asserted ones: SDL builds its udev
device support when the header is there; the engine uses no subsystem that needs it, and it is
listed so the build matches the release host's.) It also fails if SDL was configured with
its dummy tray (`SDL_TRAY_DUMMY`): `mcrfpy.Tray` needs SDL's own, which needs no `-dev`
package (it loads AppIndicator and GTK 3 when a tray is made).
SDL_mixer is built with its own decoders only (WAV, FLAC, MP3, Ogg Vorbis): no codec library is
needed. libtcod-headless is built without SDL.

---

## Without root access

The `-dev` packages are only headers plus `.so` symlinks; the runtime libraries
are usually already installed. Unpack them into a local prefix instead:

```bash
tools/fetch_dev_headers.sh              # -> build-sysroot/ (apt-get download + dpkg -x)
export MCRF_SYSROOT=$PWD/build-sysroot  # read by build_deps.sh, build_python.sh and CMake
make deps && make
```

You still need `xvfb` for the tests (or use the null-backend build below for display-free logic work).

---

## What `make deps` does

`tools/build_deps.sh` (each step is skipped if already staged; `--clean` rebuilds):

| Step | Detail |
|------|--------|
| Submodules | `git submodule update --init --depth 1` for SDL, SDL_mixer, libtcod-headless, cpython, json, RapidXML, ghostty, plus libtcod's nested `src/vendor/utf8proc` |
| SDL 3.4.22 / SDL_mixer 3.2.6 | CMake shared builds in `build-deps/` (the submodules stay clean) → `__lib/libSDL3.so.0*`, `__lib/libSDL3_mixer.so.0*` (`RUNPATH=$ORIGIN`); the driver and decoder assertions above |
| libtcod-headless 2.2.2 (`mcrf-pinned`) | `-DLIBTCOD_SDL3=OFF`, `LIBTCOD_{UTF8PROC,LODEPNG,STB}=vendored`, PIC → `__lib/libtcod.so*`. With the defaults, libtcod depends on a `libutf8proc.so.3` reachable only through a RUNPATH into its build tree; the script fails if that happens. |
| CPython 3.15 | `tools/build_python.sh` (below) |
| libghostty-vt 1.0.1 | `tools/build_libghostty.sh native`: `zig build -Demit-lib-vt` on `modules/ghostty` (pinned to the `emscripten-lib-vt-1.0.1` branch of `jmccardle/ghostty`: upstream `vt-1.0.1` plus the commits that make it build for Emscripten) → static `__lib_static/ghostty-vt/{include,lib}`. Linked into the executable, so nothing is added to `lib/`. See below. |
| `deps/` | include links: `deps/{cpython,Python,libtcod,SDL3,SDL3_mixer}` → `modules/...` |

### libghostty-vt and Zig

libghostty-vt (the terminal emulator core of [Ghostty](https://ghostty.org), MIT) is built
with Zig, which must be **exactly 0.17.1**. `tools/build_libghostty.sh` picks Zig in this
order: `$ZIG` (a path or a command name; a wrong version is an error), a `zig` on `PATH`
that is 0.17.1, else it downloads the official tarball for the host into `build-deps/`
(gitignored), checked against a sha256 pinned in the script. **Zig is provisioned
automatically on x86_64 and aarch64 Linux only**; on any other host install Zig 0.17.1 and set
`ZIG=/path/to/zig`. A PATH `zig` of another version is ignored with a message. An up-to-date
staged archive needs neither Zig nor the network.

- **CPU.** The Linux archive is built for the baseline CPU of the host architecture
  (x86_64 or aarch64, glibc; needs glibc 2.36+ at link time for `arc4random_buf`), not for the
  build machine, so a cached or packaged archive runs anywhere. All targets are stripped.
- **Network.** Ghostty's Zig package dependencies are fetched over https during the build into
  `build-deps/zig-pkg` and `build-deps/zig-global-cache` (or `$ZIG_GLOBAL_CACHE_DIR`); the
  engine build needs no network. A build that fails on a network error is repeated, up to 3
  attempts; any other failure is final. Nothing is written inside `modules/ghostty`.
- **Time.** About 8 minutes the first time (Zig download, package fetch, compile); seconds
  with a warm cache. `--clean` rebuilds. Uncommitted edits inside `modules/ghostty` are not
  noticed by the up-to-date check: use `--clean` after making them.
- **Archive.** One static archive serves the Release, debug and sanitizer builds. Zig's
  `compiler_rt` member is not shipped as is in the Linux and Windows archives (its weak
  `memcpy` & co. would capture the engine's own calls); the target's runtime (libgcc, libc)
  supplies the helpers it provided. Where that runtime lacks one, `compiler_rt` is kept
  reduced to exactly the missing helpers, every other symbol made local; with the pinned
  fork no target lacks one, so nothing is kept. Weak C library functions Zig emits elsewhere
  (on aarch64, `memset` in the main object) are made local too. A link gate then fails the
  build, listing the symbols, if anything the archive leaves undefined is not defined by the
  target's runtime libraries (found through its `gcc`), if the archive exports a C library
  function, or if it defines a sanitizer runtime entry point (`__ubsan_handle_*`,
  `__asan_*`, ...), which would capture the engine's own sanitizer reports (#716). The
  WebAssembly archive gets only the sanitizer check and a check that it does not reference
  `__extendxftf2`, which emscripten's compiler-rt lacks (needs `emnm`, from an active emsdk).
- **Cross-building** a Linux archive for the other architecture (for CI or checking):
  `tools/build_libghostty.sh linux-aarch64 --dest=DIR` (needs `aarch64-linux-gnu-gcc` and its
  binutils for the gate).
  `curl` and `xz` are needed only to download Zig.
- **Windows and WebAssembly** variants are built by `build_deps_windows.sh` and
  `build_deps_wasm.sh` (into `__lib_windows/ghostty-vt/` and `__lib_wasm/ghostty-vt/`).
  `mcrogueface --version` prints the linked libghostty-vt version.

### CPython and its variants

`tools/build_python.sh` configures out-of-tree in `build-cpython315*/` with
`--enable-shared --without-system-libmpdec`, then stages the library, the
extension modules (`<dir>/Python/lib.linux-<machine>-3.15/`, `<machine>` as `uname -m`), the stdlib
(`<dir>/Python/Lib/`) and that build's own `pyconfig.h` (`<dir>/include/`).
A build dir configured with other arguments is reconfigured (they are recorded in
`build-cpython315*/configure.args`).

**OpenSSL: built for the package floor.** Packages do not ship OpenSSL; `_ssl` and
`_hashlib` load the host's `libssl3`, and the oldest supported host (Ubuntu 24.04) has
OpenSSL 3.0.13. Compiled against a newer OpenSSL's headers they record newer symbol
versions (`OPENSSL_3.2.0`, ...) and fail to load there. So every variant is configured
`--with-openssl=build-openssl-floor/`, which `tools/fetch_floor_openssl.sh` fills (once;
needs `curl` and `dpkg-deb`) with Ubuntu 24.04's `libssl-dev` headers (a SHA256-pinned
`.deb` from archive.ubuntu.com / ports.ubuntu.com, x86_64 and aarch64) and links to the
host's own `libssl.so.3` / `libcrypto.so.3`. OpenSSL 3 is backward compatible, so the
modules run on 3.0 and every later 3.x. The build then fails if any module needs a symbol
version above the floor; check a staged dir with
`tools/build_python.sh --check-openssl __lib/Python/lib.linux-<machine>-3.15`
(`tests/unit/cpython_openssl_floor_test.py` checks the engine's own). The host still needs
the OpenSSL 3 runtime library (`libssl3t64`, installed by `libssl-dev`).

| Variant | Library | Dir | Build | Used by |
|---------|---------|-----|-------|---------|
| default | python3.15 | `__lib/` | `make python` | `make` |
| free-threaded | python3.15t | `__lib_ft/` | `make python-ft` | `make free-threaded` |
| pydebug | python3.15d | `__lib_debug/` | `make python-debug` | `make debug`, `asan`, fuzzing |
| free-threaded pydebug + TSan | python3.15td | `__lib_tsan/` | `make python-tsan` | `make tsan` |

CMake selects the variant from `MCRF_FREE_THREADED_PYTHON` / `MCRF_DEBUG_PYTHON`
and overlays its directory on `__lib/` in the build's `lib/`. The interpreter
version comes from `MCRF_PYTHON_VERSION` in `CMakeLists.txt`.

**3.15 note:** `configure` no longer falls back to the bundled libmpdec on its
own. Without libmpdec-dev *or* `--without-system-libmpdec`, `_decimal` is
silently skipped and `decimal` drops to the slow pure-Python implementation.

### Windows and WebAssembly targets

Cross-builds need their own libraries; `make deps` does not stage them. `make windows`
still needs `make deps` first (the build copies the Linux CPython's stdlib), and
`make package-windows` needs `make linux`: packaging runs on the Linux interpreter.

```bash
make deps-windows     # tools/build_deps_windows.sh: CPython (python.org embeddable, sha256-pinned),
                      # FreeType, SDL3 + SDL3_mixer (SDL3.dll, SDL3_mixer.dll), libtcod (built from the
                      # submodules with MinGW) and libghostty-vt (Zig cross-build, static) -> __lib_windows/
make windows          # MinGW-w64 cross-build (needs g++-mingw-w64-x86-64-posix, curl, unzip)

source ~/emsdk/emsdk_env.sh
tools/build_deps_wasm.sh   # SDL3 + SDL3_mixer (static, from the same submodules, not Emscripten's
                           # ports), libtcod, libghostty-vt (Zig) and CPython for Emscripten
make python-wasm      # tools/build_python_wasm.sh: cross-builds modules/cpython for Emscripten
make wasm-game        # or: make wasm / make playground
make package-web      # dist/McRogueFace-<v>-WASM.zip from build-wasm-game/
```

The web build is pinned to **emsdk 5.0.0**, the toolchain releases are built and tested with
(`EMSDK_PIN` in `tools/build_deps_wasm.sh`, which warns when the active emsdk differs, and
`EMSDK_VERSION` in `.gitea/workflows/ci.yaml`). Install it once with
`~/emsdk/emsdk install 5.0.0 && ~/emsdk/emsdk activate 5.0.0`. Everything built for the web
(libtcod, CPython, the engine) must come from the same emcc: after switching versions, rebuild
those outputs.

`make python-windows` (the CPython step of `deps-windows`) needs the `modules/cpython` submodule (it reads the pinned
version from `Include/patchlevel.h`), so the DLL and headers always match.

FreeType for Windows comes from `modules/freetype`, pinned to a current release (2.14.3; the
Linux build host, Debian 13, ships 2.13.3; `FREETYPE_VERSION` in `tools/build_deps_windows.sh`
must match the submodule). It is linked statically into the engine, so text rasterises to the same pixels as on Linux
(#566, gated by `tests/regression/issue_566_windows_freetype_test.py` under Wine). The Linux
build still uses the host's FreeType at run time; a host with a different release can hint
differently.

---

## Running the tests

```bash
(cd tests && xvfb-run -a -s "-noreset" python3 run_tests.py)
make test     # from the project root: the suite, then make shots
make shots    # every snippet on an OpenGL 3.3 core and an OpenGL ES 3.0 context: byte-identical
```

- Drawing needs an X display even with `--headless`; `xvfb-run` provides one (or
  `python3 run_tests.py -j N`, which starts its own Xvfb servers).
- The runner sets `SDL_AUDIO_DRIVER=dummy`, SDL's stand-in for an audio device, so the suite
  needs no sound card.
- Every asset the suite loads is in git: the engine's own (`assets/`, listed in
  `cmake/engine_assets.txt`) and the test fixtures under `tests/assets/` and
  `tests/fixtures/`. A few tests need inputs that are not: docs generated by
  `tools/generate_all_docs.sh`, a Windows or ASan build, and one paid sprite pack
  (`shade_sprite`). The runner lists them in `EXTERNAL_INPUTS` and reports them as
  **SKIP** with the missing path when absent — counted separately, never as a pass.
  `--no-skip` makes them fail.
- A suite run must leave `git status` clean; CI checks this.

### Null-backend build (no display, no Xvfb)

```bash
make null    # build-null/: cmake -DMCRF_BACKEND=null
```

This links no SDL, X11 or OpenGL and runs with `DISPLAY` unset, with
`--headless` only. Python, scenes, textures, text metrics, grids, timers and
animations work; anything that draws or reads pixels (screenshots, render
targets, shaders, 3D drawing) and audio files raise an error saying the build
has no rasterizer (or decoder). It suits simulation/logic work rather than the
full test suite; `make null-test` runs its own test.

---

## Using pre-built dependencies

If you have a `build_deps.tar.gz` (see below), skip `make deps`:

```bash
tar -xzf /path/to/build_deps.tar.gz   # provides __lib/, __lib_static/ and deps/
make
```

### Creating a build_deps archive

```bash
mkdir -p build_deps_staging/deps
cp -r __lib build_deps_staging/                     # includes __lib/include/pyconfig.h
cp -r __lib_static build_deps_staging/              # libghostty-vt (static archive + headers)
cp -rL deps/libtcod deps/Python deps/SDL3 deps/SDL3_mixer build_deps_staging/deps/
cp -r deps/platform build_deps_staging/deps/
(cd build_deps_staging && tar -czf ../build_deps.tar.gz __lib __lib_static deps)
rm -rf build_deps_staging
```

---

## Verify the build

```bash
cd build
./mcrogueface --version                     # Python 3.15.x (McRogueFace embedded)
xvfb-run -a ./mcrogueface --headless -c "import mcrfpy; print('Success')"
readelf -d mcrogueface | grep RUNPATH       # [$ORIGIN/./lib] -- relocatable
ldd mcrogueface | grep -i sdl               # libSDL3_mixer.so.0 and libSDL3.so.0, both from ./lib
```

The binary finds its bundled libraries through `$ORIGIN/lib`, so `build/`
(or an extracted package) can be moved anywhere and run directly.

---

## Troubleshooting

**`make deps` fails fetching a submodule** — every pinned commit must be
reachable from its remote (`git submodule status` shows the pins). A pin that
only exists in someone's local clone cannot be fetched by anyone else.

**FreeType / X11 not found, or `SDL was configured without features McRogueFace needs`** —
install the `-dev` packages listed at the top (the SDL message names the package), or use
`tools/fetch_dev_headers.sh` + `MCRF_SYSROOT`.

**`<dir>/libpython3.15*.so.1.0 not found` at CMake time** — build that variant
first; the message names the exact `tools/build_python.sh` command.

**`CPython modules need a newer OpenSSL than the package floor's`** — `_ssl`/`_hashlib`
were compiled against the host's newer OpenSSL headers (see "OpenSSL: built for the
package floor" above). `tools/build_python.sh --clean` rebuilds against the floor's.

**Python standard library missing** — `ls __lib/Python/Lib/os.py` should exist;
re-run `make deps` (or `tools/build_python.sh`).

**libtcod** — `ls -la __lib/libtcod.so*` should show
`libtcod.so -> libtcod.so.2 -> libtcod.so.2.2.2`, and
`readelf -d __lib/libtcod.so.2 | grep -E 'NEEDED|RUNPATH'` should list only
libz/libstdc++/libm/libgcc_s/libc with no RUNPATH.

---

## Build times (approximate, 12 cores)

| Component | Time |
|-----------|------|
| `make deps` (SDL3 + SDL3_mixer + libtcod + CPython) | ~3 minutes |
| libghostty-vt (first run, incl. Zig download) | ~8 minutes |
| McRogueFace | ~1 minute |
| Pre-built deps archive + McRogueFace | ~1 minute |

## Runtime dependencies

The executable links `libfreetype.so.6` and the C/C++ runtime, and no window-system library;
the bundled libtcod needs `libz.so.1`. SDL loads the rest at run time (libX11 and its
extensions, GL, ALSA; PipeWire, PulseAudio and Wayland when present; GTK 3 and AppIndicator when a game makes a tray icon). CPython's extension modules need a few more
(`libzstd.so.1`/`libuuid.so.1` for `_zstd`/`_uuid`, ...). The package lists are in README.md.
Python, libtcod, SDL3 and SDL3_mixer are bundled in `lib/`; libghostty-vt is linked statically.
