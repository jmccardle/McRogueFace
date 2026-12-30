# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Gitea-First Workflow

**IMPORTANT**: This project uses Gitea for issue tracking, documentation, and project management. Always consult and update Gitea resources before and during development work.

**Forgejo Instance**: https://dev.ffwf.net/forgejo/john/McRogueFace

### Core Principles

1. **Gitea is the Single Source of Truth**
   - Issue tracker contains current tasks, bugs, and feature requests
   - Wiki contains living documentation and architecture decisions
   - Use Gitea MCP tools to query and update issues programmatically

2. **Always Check Gitea First**
   - Before starting work: Check open issues for related tasks or blockers
   - Before implementing: Read relevant wiki pages per the [Development Workflow](https://dev.ffwf.net/forgejo/john/McRogueFace/wiki/Development-Workflow) consultation table
   - When using `/roadmap` command: Query Gitea for up-to-date issue status
   - When researching a feature: Search Gitea wiki and issues before grepping codebase
   - When encountering a bug: Check if an issue already exists

3. **Create Granular Issues**
   - Break large features into separate, focused issues
   - Each issue should address one specific problem or enhancement
   - Tag issues appropriately: `[Bugfix]`, `[Major Feature]`, `[Minor Feature]`, etc.
   - Link related issues using dependencies or blocking relationships

4. **Document as You Go**
   - When work on one issue interacts with another system: Add notes to related issues
   - When discovering undocumented behavior: Note it for wiki update
   - When documentation misleads you: Note it for wiki correction
   - After committing code changes: Update relevant wiki pages (with user permission)
   - Follow the [Development Workflow](https://dev.ffwf.net/forgejo/john/McRogueFace/wiki/Development-Workflow) for wiki update procedures

5. **Cross-Reference Everything**
   - Commit messages should reference issue numbers (e.g., "Fixes #104", "Addresses #125")
   - Issue comments should link to commits when work is done
   - Wiki pages should reference relevant issues for implementation details
   - Issues should link to each other when dependencies exist

### Workflow Pattern

```
┌─────────────────────────────────────────────────────┐
│ 1. Check Gitea Issues & Wiki                       │
│    - Is there an existing issue for this?          │
│    - What's the current status?                    │
│    - Are there related issues or blockers?         │
└─────────────────┬───────────────────────────────────┘
                  │
                  ▼
┌─────────────────────────────────────────────────────┐
│ 2. Create Issues (if needed)                       │
│    - Break work into granular tasks                │
│    - Tag appropriately                             │
│    - Link dependencies                             │
└─────────────────┬───────────────────────────────────┘
                  │
                  ▼
┌─────────────────────────────────────────────────────┐
│ 3. Do the Work                                      │
│    - Implement/fix/document                        │
│    - Write tests first (TDD)                       │
│    - Add inline documentation                      │
└─────────────────┬───────────────────────────────────┘
                  │
                  ▼
┌─────────────────────────────────────────────────────┐
│ 4. Update Gitea                                     │
│    - Add notes to affected issues                  │
│    - Create follow-up issues for discovered work   │
│    - Update wiki if architecture/APIs changed      │
│    - Add documentation correction tasks            │
└─────────────────┬───────────────────────────────────┘
                  │
                  ▼
┌─────────────────────────────────────────────────────┐
│ 5. Commit & Reference                              │
│    - Commit messages reference issue numbers       │
│    - Close issues or update status                 │
│    - Add commit links to issue comments            │
└─────────────────────────────────────────────────────┘
```

### Benefits of Gitea-First Approach

- **Reduced Context Switching**: Check brief issue descriptions instead of re-reading entire codebase
- **Better Planning**: Issues provide roadmap; avoid duplicate or contradictory work
- **Living Documentation**: Wiki and issues stay current as work progresses
- **Historical Context**: Issue comments capture why decisions were made
- **Efficiency**: MCP tools allow programmatic access to project state

### MCP Tools Available

Claude Code has access to the `forgejo` MCP server (John's own project, `/home/john/Development/forgejo-mcp`). It exposes seven resource-oriented tools plus a built-in manual:
- `list_gitea` - List issues, labels (with IDs), milestones, comments, releases, wiki pages, PRs, etc.
- `get_gitea` - Get a single issue, PR, wiki page, or repository
- `create_gitea` - Create issues (supports `labels=[ids]` at creation), comments, labels, milestones, releases, wiki pages, PRs
- `edit_gitea` - Edit issues (including `state="closed"`), comments, labels, milestones, releases, wiki pages
- `delete_gitea` - Delete comments, labels, milestones, releases, wiki pages
- `link_gitea` / `unlink_gitea` - Add/remove issue labels (`type="issue_label"`), dependencies, and blocking relationships
- `gitea_manual` - Look up full documentation for any action/resource combination

Use these tools liberally to keep the project organized!

### Gitea Label System

**IMPORTANT**: Always apply appropriate labels when creating new issues!

The project uses a structured label system to organize issues:

**Label Categories:**

1. **System Labels** (identify affected codebase area):
   - `system:rendering` - Rendering pipeline and visuals
   - `system:ui-hierarchy` - UI component hierarchy and composition
   - `system:grid` - Grid system and spatial containers
   - `system:animation` - Animation and property interpolation
   - `system:python-binding` - Python/C++ binding layer
   - `system:input` - Input handling and events
   - `system:performance` - Performance optimization and profiling
   - `system:documentation` - Documentation infrastructure
   - `system:procgen` - Procedural Generation (Noise, BSP, Heightmap)

2. **Priority Labels** (development timeline):
   - `priority:tier1-active` - Current development focus - critical path to v1.0
   - `priority:tier2-foundation` - Important foundation work - not blocking v1.0
   - `priority:tier3-future` - Future features - deferred until after v1.0
   - `priority:tier4-deferred` - Deferred indefinitely

3. **Type/Scope Labels** (effort and complexity):
   - `Major Feature` - Significant time and effort required
   - `Minor Feature` - Some effort required to create or overhaul functionality
   - `Tiny Feature` - Quick and easy - a few lines or little interconnection
   - `Bugfix` - Fixes incorrect behavior
   - `Refactoring & Cleanup` - No new functionality, just improving codebase
   - `Documentation` - Documentation work
   - `Demo Target` - Functionality to demonstrate

4. **Workflow Labels** (current blockers/needs):
   - `workflow:blocked` - Blocked by other work - waiting on dependencies
   - `workflow:needs-documentation` - Needs documentation before or after implementation
   - `workflow:needs-benchmark` - Needs performance testing and benchmarks
   - `Alpha Release Requirement` - Blocker to 0.1 Alpha release

**When creating issues:**
- Apply at least one `system:*` label (what part of codebase)
- Apply one `priority:tier*` label (when to address it)
- Apply one type label (`Major Feature`, `Minor Feature`, `Tiny Feature`, or `Bugfix`)
- Apply `workflow:*` labels if applicable (blocked, needs docs, needs benchmarks)

**Example label combinations:**
- New rendering feature: `system:rendering`, `priority:tier2-foundation`, `Major Feature`
- Python API improvement: `system:python-binding`, `priority:tier1-active`, `Minor Feature`
- Performance work: `system:performance`, `priority:tier1-active`, `Major Feature`, `workflow:needs-benchmark`

**Applying labels via MCP** (validated 2026-07-02): label operations work correctly with multi-ID arrays.
- At creation: `create_gitea(resource="issue", labels=[3, 14], ...)`
- On existing issues: `link_gitea(type="issue_label", index=N, labels=[ids])` (additive) / `unlink_gitea(type="issue_label", index=N, label_id=id)`
- To look up IDs at runtime: `list_gitea(resource="label")` includes each label's numeric ID

(An older Gitea MCP server, v0.07, had an ID-mapping bug — report archived in `.archive/GITEA_MCP_LABEL_BUG_REPORT.md`. The one-label-at-a-time workaround is no longer needed.)

**Label ID Reference** (re-validated against `list_gitea` 2026-07-02):
```
1=Major Feature, 2=Minor Feature, 3=Tiny Feature, 4=Demo Target, 5=Documentation,
6=Alpha Release Requirement, 7=Refactoring & Cleanup, 8=Bugfix,
9=system:grid, 10=system:animation, 11=system:ui-hierarchy, 12=system:python-binding,
13=system:performance, 14=system:documentation, 15=system:rendering, 16=system:input,
17=priority:tier1-active, 18=priority:tier2-foundation, 19=priority:tier3-future,
20=workflow:needs-documentation, 21=workflow:needs-benchmark, 22=workflow:blocked,
140=priority:tier4-deferred, 141=system:procgen
```

## Build System

McRogueFace uses a unified Makefile for both Linux native builds and Windows cross-compilation.

**IMPORTANT**: All `make` commands must be run from the **project root directory** (`/home/john/Development/McRogueFace/`), not from `build/` or any subdirectory.

### Quick Reference

```bash
# Fresh clone: build SDL3, SDL3_mixer, libtcod, CPython into __lib/ (and libghostty-vt, static, into __lib_static/) first (see BUILD_FROM_SOURCE.md)
make deps               # no root? tools/fetch_dev_headers.sh + export MCRF_SYSROOT=...

# Linux builds
make                    # Build for Linux (default target)
make linux              # Same as above
make run                # Build and run
make clean              # Remove Linux build artifacts
make hooks              # Release build with the test hooks (build-hooks/, never packaged)
make null               # The null backend (build-null/: no SDL/GL/X11, --headless only)

# Windows cross-compilation (requires MinGW-w64)
make windows            # Release build for Windows
make windows-debug      # Debug build with console output
make clean-windows      # Remove Windows build artifacts

# Distribution packages
make package-linux      # dist/McRogueFace-<v>-Linux.tar.gz
make package-windows    # dist/McRogueFace-<v>-Windows.zip
make package-all        # both desktop packages (one package per platform, #435)
make package-web        # dist/McRogueFace-<v>-WASM.zip (needs emsdk)

# Cleanup
make clean-all          # Remove all builds and packages
make clean-dist         # Remove only distribution packages
```

### Build Outputs

| Command | Output Directory | Executable |
|---------|------------------|------------|
| `make` / `make linux` | `build/` | `build/mcrogueface` |
| `make windows` | `build-windows/` | `build-windows/mcrogueface.exe` |
| `make windows-debug` | `build-windows-debug/` | `build-windows-debug/mcrogueface.exe` |
| `make hooks` | `build-hooks/` | `build-hooks/mcrogueface` (test hooks; never packaged) |
| `make null` | `build-null/` | `build-null/mcrogueface` (null backend, `--headless` only) |
| `make package-*` | `dist/` | `.tar.gz` or `.zip` archives |

The web builds are in [Build Variants](#build-variants) below.

### Prerequisites

**Linux build:**
- CMake 3.14+
- GCC/G++ with C++17 support
- Libraries in `__lib/` (libpython3.15, libtcod, SDL3, SDL3_mixer), produced by `make deps`;
  the `-dev` packages `BUILD_FROM_SOURCE.md` lists

**Windows cross-compilation:**
- MinGW-w64 (`x86_64-w64-mingw32-g++-posix`)
- Libraries in `__lib_windows/` directory
- Toolchain file: `cmake/toolchains/mingw-w64-x86_64.cmake`

### Library Dependencies

The build expects pre-built libraries in:
- `__lib/` - Linux shared libraries (libpython3.15.so, `libSDL3.so.0`, `libSDL3_mixer.so.0`, libtcod.so)
- `__lib_static/ghostty-vt/` - libghostty-vt static archive + headers (link input only; built with Zig 0.17.1 by `tools/build_libghostty.sh`, not shipped)
- `__lib/Python/Lib/` - Python standard library source
- `__lib/Python/lib.linux-<machine>-3.15/` - Python extension modules (.so; `x86_64` or `aarch64`)
- `__lib_windows/` - Windows DLLs and libraries (SDL3 and SDL3_mixer in `__lib_windows/sdl3/`)
- `__lib_wasm/sdl3/` - SDL3 and SDL3_mixer for Emscripten (static)

### Manual CMake Build

If you need more control over the build:

```bash
# Linux
mkdir build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make -j$(nproc)

# Windows cross-compile
mkdir build-windows && cd build-windows
cmake .. -DCMAKE_TOOLCHAIN_FILE=../cmake/toolchains/mingw-w64-x86_64.cmake \
         -DCMAKE_BUILD_TYPE=Release
make -j$(nproc)

# Windows debug with console
cmake .. -DCMAKE_TOOLCHAIN_FILE=../cmake/toolchains/mingw-w64-x86_64.cmake \
         -DCMAKE_BUILD_TYPE=Debug \
         -DMCRF_WINDOWS_CONSOLE=ON
```

### Distribution Packaging

The packaging system creates self-contained archives with:
- Executable
- Required shared libraries
- Assets (sprites, fonts, audio)
- Python scripts
- Python stdlib (all of it, minus the exclusions in `runtime.py`: tests, idle, tkinter, ...)

There is one package per platform and no light/full variants (#435, #399):
`McRogueFace-<v>-Linux.tar.gz`, `McRogueFace-<v>-Windows.zip`, `McRogueFace-<v>-WASM.zip`.

Packaging tools:
- `src/pylib/mcrf_project/runtime.py` - **the** definition of what a package contains
  (the runtime: binary, libraries, filtered stdlib). Read from a built engine directory;
  every version-dependent name is discovered, never written down. Ships with the engine
  (copied to `lib/Python/Lib/` by the `mcrf_pylib` CMake target).
- `tools/package.sh` - thin wrapper: `build/mcrogueface -m mcrf_project package-engine`
  with the git version. Games use the same code: `mcrogueface -m mcrf_project dist` (#420).
  Never re-list runtime files anywhere else; that duplication is how #420 happened.
- `runtime.web_archive()` - **the** definition of a web package (#474): a flat zip,
  `index.html` (the build's `mcrogueface.html`) + `mcrogueface.{js,wasm,data}`, from a
  game-shell web build only. `make package-web` (engine release, `McRogueFace-<v>-WASM.zip`;
  `package-web-sdl3` for the SDL3 backend, into `dist/sdl3/`) and `mcrf_project dist --platform
  web` (games) both use it. Flat with `index.html` at the root is what itch.io, static hosts
  and folder URLs serve.
- A game's other-platform package has the running engine's backend (#773):
  `Runtime.backend` is `MCRF_BACKEND` from the build's CMake cache. `dist --platform windows`
  from an engine in a source tree takes the tree's one Release Windows build of that backend
  (whatever its directory is called; none or two is an error naming `make windows[-sdl3]`, never
  another backend's build or an install), and `dist --platform web` configures the game's web
  build with `-DMCRF_BACKEND=<it>` (`tests/regression/issue_773_backend_sibling_test.py`).
- License notices: every package, engine or game, on every platform, carries `LICENSE.md` and
  `THIRD_PARTY_LICENSES.md` at its root (Windows also `PYTHON-LICENSE.txt`, python.org's notice
  for its embeddable build). The build copies them beside the binary (`mcrf_notices` target);
  `runtime.copy_notices()` and `web_archive()` take them from there, and fail if absent
  (`runtime.PLATFORM_NOTICES` is the list). A library a package newly ships needs a row in
  THIRD_PARTY_LICENSES.md's shipped-libraries table, or `tests/packaging/license_notices_*_test.py`
  and `tools/smoke_package.py` (via `tools/license_notices.py`) fail. A `.wasm` keeps no names,
  so the web package's libraries are read from its build: every web build writes the linker's
  map (`mcrogueface.linkmap`), and `tools/license_notices.py <build> web-build` (run by both
  package-web targets before they zip, and `license_notices_web_test.py` on
  `MCRF_WEB_BUILD_DIR`) requires every input in it but the engine's own objects to match a Web row.
- A game's `engine-version` in `mcrf.toml` (#718; `src/pylib/mcrf_project/version.py` has the
  order and the `-dev` rule): "0.7.0" exactly (also selects that install) or ">=0.7.0". `locate()`
  checks it for every command and target platform, `locate_web()` also against the source tree.
  An engine's version is read from the engine (`Runtime.version`): the running one's
  `mcrfpy.__version__`, else the `MCRF_ENGINE_VERSION=` marker in its binary
  (`src/McRogueFaceVersion.h`), else a release's `docs/manifest.json`; unknown fails a requirement.
- `tools/version.sh` - prints `MCRFPY_VERSION` from `src/McRogueFaceVersion.h`, the only
  source of truth for the version, `-dev` included (#475). Nothing reads git tags for it.

#### Engine assets: one list (#717)

`assets/` is tracked (not gitignored) and holds only what the engine ships:
`McRogueFaceMono-Regular.ttf` + `McRogueFaceMono-OFL.txt`, `kenney_tinydungeon.png` +
`tinydungeon.tsx`, `sfx/splat1.ogg` (Freesound 394872, CC0), and `models/crystal.glb` (static)
and `models/sprout.glb` (skinned; 3 joints; clips `idle`, `walk`), both written by
`tools/build_sample_models.py` (deterministic; `tests/unit/sample_models_test.py` regenerates
and compares). **`cmake/engine_assets.txt` is THE list**: `cmake/EngineAssets.cmake` reads it
(a listed file that is missing is a configure error), the `mcrf_assets` target replaces
`<build>/assets` with exactly those files on every build (as does the fuzz harness), an
engine web build preloads them file by file, and `package-engine` refuses a build whose
`assets/` differs (`runtime.check_engine_assets`, against `<build>/engine_assets.txt`, the list the build
copied, so it runs wherever the build directory is). The list's rules are the same, and as
strict, in CMake and in `runtime.parse_asset_list`: plain forward-slash paths from `assets/`,
nothing twice. Never `copy_directory` assets. To add an
asset: track the file, add it to the list, and add a row to the "Shipped assets" table of
`THIRD_PARTY_LICENSES.md` (with a summary entry and section for its licence);
`tools/license_notices.py` fails any package, web included, that ships an asset with no row,
and `tests/unit/engine_assets_list_test.py` holds list, `git ls-files assets`, build and table
together. Game projects are untouched: `mcrf_project` packages the game's own `assets/`.
Test-only files go in `tests/assets/` or `tests/fixtures/`, never `assets/`. No test may
skip for a missing engine asset; `EXTERNAL_INPUTS` in `tests/run_tests.py` is for generated
docs, other builds and the one paid pack (`shade_sprite`, found only through the
`MCRF_PUNY_CHARACTERS_DIR` environment variable; never put it in `assets/`).

#### Linux package: the library closure and the clean-distro gate (#525)

**What `lib/` ships is the binary's DT_NEEDED closure inside the build's `lib/`**
(`Runtime.linux_libraries()`: the binary and the extension modules, transitively, read from the
ELF, each under the name recorded; never a written list of library names), the Linux twin of
the Windows PE-import rule: CPython, libtcod, `libSDL3.so.0` and `libSDL3_mixer.so.0`.
`libSDL3_mixer` is built with `RUNPATH=$ORIGIN`, because a RUNPATH is not used for dependencies
of dependencies. SDL_mixer carries its own decoders, so no codec library is shipped or needed.
**SDL opens its window-system and audio libraries with dlopen**: X11 and its extensions, GL,
ALSA, and when present PipeWire, PulseAudio and Wayland are the host's (README.md's lists),
invisible to `ldd`. `tools/package.sh` packages `BUILD_DIR`/`WINDOWS_BUILD_DIR` (default
`build`, `build-windows`) into `DIST_DIR`, and the packaging tests package the build under test
(the running engine; `MCRF_WINDOWS_BUILD_DIR`, `tests/packaging/_builds.py`). OpenSSL is the
host's too, so CPython's `_ssl`/`_hashlib` are always compiled against the floor's (Ubuntu
24.04, 3.0.13) headers (`tools/fetch_floor_openssl.sh`, pinned `.deb`), and `build_python.sh`
fails if one needs an `OPENSSL_x.y.z` symbol version above that (`--check-openssl`). The floor
is Debian 13 / Ubuntu 24.04 (glibc 2.38). `tools/smoke_package.py` runs the unpacked package in
clean `debian:13-slim` and `ubuntu:24.04` containers (podman or docker; `--no-clean-distro` is
a developer opt-out that `tools/release.sh` never passes). It installs ONLY the packages
README.md documents (`ENGINE_PACKAGES` + `STDLIB_PACKAGES` in that file), requires `ldd` to find
every dependency of the binary and of every ELF under `lib/` (extension modules included), and
only then installs Xvfb and runs the package, directly, with no `run.sh`. Every container run
records what the loader initialised (`LD_DEBUG=files`): each library outside the package must
come from a documented package, `REQUIRED_LOADS` (the X11 extensions, GL and ALSA that
`tools/sdl3_common.sh` asserts SDL was built with) must be among them, and a sound must play
(SDL's real ALSA driver on ALSA's null PCM); then `RECOMMENDED_PACKAGES` install and
`RECOMMENDED_LOADS` (PipeWire, PulseAudio) must load. Last, the optional tier (#732 S4a, the tray): the
tray probe (`TRAY_PROBE`, windowed) must raise naming `OPTIONAL_PACKAGES` (GTK 3, ayatana-appindicator),
then they install, a tray must be made, used and closed, `OPTIONAL_LOADS` must load, and every
library that run loaded (with SDL's dummy audio driver) must come from a documented package or
the optional packages' own hard dependency closure (`DEPENDS_CLOSURE`: alternatives and virtual
packages count only for the candidates installed). The menu is never opened (no tray host), so
libraries GTK loads only at menu layout are not gated. SDL loads them with dlopen only when a tray is made, so they are
never needed to start; `tools/sdl3_common.sh` (`sdl3_assert_tray`) fails an SDL configured with the
dummy tray on Linux or Windows. The Windows gate makes and closes a tray under Wine.

**Default game boot (#704).** On every platform the gate first starts the unpacked package
with no script argument, windowed, so it runs `scripts/game.py` as a player's launch does:
desktop (host, the clean containers, Wine) as `--screenshot`, which must exit 0, write the
image and print no traceback or `mcrogueface:` error (#581 makes a raising game.py exit 1);
web as `run_wasm_tests.py`'s first check, `default_game_boot` (the main loop must reach
frame 3 and the page print no Python error). Only then does it run the probe. It does not
depend on what game.py contains; `tests/packaging/issue_704_default_game_boot_test.py`
mutation-checks it on a real Linux package (raising, missing asset, syntax error, early
exit, no game.py all fail; a trivial scene passes).
Since the default game is the cookbook launcher (#720), the desktop gate then runs
`check_cookbook`: the packaged binary starts the launcher headless and launches every entry
of the package's own manifest for a few frames (a missing recipe, a stray file in
`scripts/cookbook/recipes/` or an entry that raises fails it; mutation-checked in the same
test, which also holds the package's recipes to `tests/snippets/` byte for byte). The web
equivalent is `run_wasm_tests.py::cookbook_launcher` (real Enter/Escape key events, then
every entry), which passes vacuously on a build without the launcher (the playground, a
game's own web build).
`tests/packaging/issue_525_linux_closure_packaged_test.py` checks, without containers, that
`lib/` holds exactly the closure; that every DT_NEEDED of the binary and of `lib/` is shipped or
one of the host libraries README.md documents; that the binary and every library needing a
sibling carry an `$ORIGIN` RUNPATH (none absolute); and that README.md lists every package the
gate installs. `_tkinter` is not
shipped (its package is excluded).

#### Networking / async guarantee

The **`make package-linux`** package is the named, gated one for embedders
who run a network client (message bus, telemetry feed) on a background thread inside
the engine process. In that artifact, `socket`, `ssl`, `asyncio` and `selectors` all
import and work from the package's own `lib/Python/Lib` — Python sources and the
`_socket` / `_ssl` / `_asyncio` / `select` C extensions alike.

This is gated, not assumed:

| Test | Proves |
|------|--------|
| `tests/packaging/network_stdlib_packaged_test.py` | Builds the real tarball, extracts it outside the source tree, and imports+uses all four **from the packaged binary**. Each module is mutation-checked: removing it must break the probe, so the test cannot silently lose its teeth. |
| `tests/integration/background_thread_network_test.py` | A background thread does real socket / selectors / TLS / asyncio work **off the main thread** while the main thread keeps completing frames, then hands its result back under `mcrfpy.lock()`. |

Both run in the default suite. The alternate-build suites (`make debug-test`,
`asan-test`, `tsan-test`, `valgrind-test`) pass `--exclude=packaging`, because
`tools/package.sh` packages the Release `build/` regardless of which build the suite
is driving — that exclusion is at the invocation site, not inside the test.

`nats-py` and friends are **not** engine dependencies and must never be vendored. The
engine's obligation stops at "the interpreter we ship can do sockets and asyncio from
a background thread"; installing a client library is the embedder's job.

#### Mutating the world from a background thread

Use `mcrfpy.lock()`, and treat it as a **mutation-only** critical section:

```python
data = bus.poll()                 # I/O OUTSIDE the lock
with mcrfpy.lock():
    entity.cell_pos = data.pos    # assignment only
```

The main thread parks until every lock holder returns, so I/O, `await`, or any blocking
wait inside the block is indistinguishable from engine stutter. The window opens once
per frame in both frame paths — `doFrame()` (windowed) and `runSimFrame()` (headless
`step()`/`advance()`). `acquire()` has no timeout, so a frame path that fails to open
the window blocks holders forever; that was #398, gated by
`tests/regression/issue_398_headless_frame_lock_test.py` (pre-fix: 12.2M `step()`
calls and the lock never opens; post-fix: 1).

### Releasing (#475)

```bash
source ~/emsdk/emsdk_env.sh
make release VERSION=0.3.1            # NEXT_VERSION defaults to 0.3.2-dev
```

`src/McRogueFaceVersion.h` is the only source of truth for the version (`tools/version.sh`
prints it): master says `X.Y.Z-dev` between releases, and nothing reads git tags for it.
`tools/release.sh` runs, failing at the first error: preflight (clean master, tag free,
emsdk / wine / `.venv-wasmtest` / a **clean** `SITE_DIR`) -> header to VERSION -> suite +
`check-snippets` -> docs, manifest (`commit: null` for a release), snippet stamps + shots
-> Linux/Windows/WASM packages, each unpacked and run by `tools/smoke_package.py` -> commit
"Release X" -> **tag, last** -> site rebuilt pinned to the tag (left uncommitted) -> playground (#813:
`make playground`, `make test-wasm`, `make deploy-playground` into `SITE_DIR`, uncommitted, then the
deployed files are booted and must report `mcrfpy.__version__ == VERSION`; the page shows that
version in its header) -> header to NEXT_VERSION, commit. It never pushes or publishes. Before the tag, `git checkout .`
undoes a failed run; after it, the error says what remains.
A pre-release (`make release VERSION=0.7.0-preview.1`, or `-rc.1`; never `-dev`) runs the same
steps except the site and playground, which stay on the last final release, and NEXT_VERSION defaults to the
cycle's own `0.7.0-dev`; its manifest says `commit: null` like a release's.

### Troubleshooting

**"No rule to make target 'linux'"**: You're in the wrong directory. Run `make` from project root.

**Library linking errors**: Ensure `__lib/` contains all required .so files. Check `CMakeLists.txt` for `link_directories(${CMAKE_SOURCE_DIR}/__lib)`.

**Windows build fails**: Verify MinGW-w64 is installed with posix thread model: `x86_64-w64-mingw32-g++-posix --version`

### Legacy Build Scripts

The following are deprecated but kept for reference:
- `build.sh` - Original Linux build script (use `make` instead)
- `GNUmakefile.legacy` - Old wrapper makefile (renamed to avoid conflicts)

## Emscripten / WebAssembly Builds

The web build is the same SDL3 backend as the desktop, compiled with Emscripten: WebGL 2
(OpenGL ES 3.0), SDL and SDL_mixer static from our submodules.

### Quick Start

```bash
source ~/emsdk/emsdk_env.sh  # Activate Emscripten SDK
tools/build_deps_wasm.sh      # Once per clone (after make deps): wasm CPython, libtcod, libghostty-vt, SDL3
make wasm                     # Full game web build
make playground               # REPL-focused web build
make serve                    # Serve at http://localhost:8080
```

### Build Variants

| Target | Output Directory | Purpose |
|--------|------------------|---------|
| `make wasm` | `build-emscripten/` | The game with the REPL shell (`shell.html`), for development |
| `make wasm-game` | `build-wasm-game/` | The shipped game, no REPL (`shell_game.html`; `make package-web`) |
| `make playground` | `build-playground/` | Minimal REPL build for interactive testing |
| `make wasm-debug` | `build-wasm-debug/` | Debug build with DWARF symbols and source maps |
| `make playground-debug` | `build-playground-debug/` | Debug playground with DWARF and source maps |

### Backends

A backend (`src/backend/<name>/`) implements the render device (`render/DeviceFactory.h`'s
`createDevice()`), the platform (`platform/Platform.h`) and audio (`audio::platform_backend()`);
CMake compiles only the selected one's directory (#755):

```bash
cmake ..                        # sdl3: desktop (Linux, Windows) and web
emcmake cmake ..                # the same backend on WebGL 2
cmake -DMCRF_BACKEND=null ..    # null backend: no window, rasterizer or audio device (`make null`)
```

**The sdl3 backend (#731).** `src/backend/sdl3/`: `Sdl3Platform.cpp` (windows, events, clipboard,
input queries), `Sdl3Keys.h` (SDL key codes to `mcrf::Key`), `Sdl3Window.h` (the window, its
vsync and frame limit), `Sdl3Context.{h,cpp}` (the one GL context), `Sdl3GL.h` (the GL subset
the device may call), `Sdl3Device.cpp` (the render device), `Sdl3Audio.cpp` (SDL_mixer) and
`Sdl3TestHooks.cpp`. SDL 3.4 and SDL_mixer 3.2 are built from the `modules/SDL` and
`modules/SDL_mixer` submodules (pinned release tags, `tools/sdl3_common.sh`) by
`tools/build_deps*.sh` on all three platforms: shared into `__lib/` (Linux; SDL_mixer with
`RUNPATH=$ORIGIN`), `__lib_windows/sdl3/` (MinGW), static into `__lib_wasm/sdl3/` (web, not
Emscripten's ports). Headers through `deps/SDL3` and `deps/SDL3_mixer`. SDL opens its
window-system and audio libraries with dlopen, so a missing -dev header silently drops a driver:
the scripts check SDL's generated `SDL_build_config.h` for the drivers we need
(`sdl3_assert_config`; Linux: X11 with XInput2/Xcursor/Xrandr/Xfixes, Wayland, GL/GLX/EGL/ES2,
ALSA, PulseAudio, PipeWire, dummy) and fail naming the -dev package; SDL_mixer is built with its
own decoders only (WAV, dr_flac, dr_mp3, stb_vorbis), checked at run time.
`tools/fetch_dev_headers.sh` fetches those headers for a machine without root.
**GL:** OpenGL 3.3 core, else OpenGL ES 3.0 with one `warnOnce`, else `DeviceError` naming both;
`MCRF_GL=core|es` forces one. The device code is the ES 3.0 subset of GL 3.3 (`Sdl3GL.h`), and
`make shots` holds the core and ES runs byte-identical; the web asks for ES 3.0 (WebGL 2) only.
**When the context exists:** it is made with the device's first surface, at startup: on the game
window, or headless on a display on an unmapped 1x1 window "McRogueFace GL"; with no display
nothing is made and drawing raises (#451: "a display" is whether SDL's video starts with the
windows' driver order, `platform::displayAvailable()`, so a Wayland-only host has one; the
engine links no window-system library, #732; a display-free `--headless` is #767; pinned by
`tests/regression/issue_601_real_pointer_mapping_test.py`, which must not find the hidden window). **Video
driver:** X11 first (it runs on Wayland desktops too, through XWayland), native Wayland only
where there is no X server, with a warning that the window cannot be positioned there;
`SDL_VIDEO_DRIVER` overrides (no test runs native Wayland). **X11 visual (#732):** every X11
window, the GL carriers included, is on the 32-bit ARGB visual (a 24- and a 32-bit window cannot
share the one context), so `Window.transparent` is a switch there; an opaque window stays at
alpha 1 with no colour mask (it is cleared opaque and every blend keeps destination alpha 1; a
mask made a Viewport3D's composite additive) and carries `_NET_WM_OPAQUE_REGION` (its whole area,
kept on resize) and SDL's `_NET_WM_BYPASS_COMPOSITOR` 1; transparent: no region, bypass 2.
`MCRF_X11_VISUAL=default` keeps SDL's 24-bit visual (transparency then absent); another value is
a `DeviceError`. Xlib is reached only in `src/backend/sdl3/Sdl3X11.cpp`, through
`SDL_LoadObject("libX11.so.6")` (the window's own `Display`; probes on a private one).
**Shown at the first frame (#732):** every window is created hidden and mapped by the device's
first `present()` of it (`platform::sdl3::presenting`), so startup changes never flash;
`Window.show()` maps at once, `hide()` keeps it unmapped through its first frame. A windowed test
that looks for the window before a frame has been presented calls `mcrfpy.window.show()`
(`_x11_input.py`'s prelude does). **Pixel format:** every window is created with the device's one
pixel format (`applyPixelFormatAttributes()`), because a context can be made current only on a
window of its own pixel format (WGL refuses any other); gate: the Windows package smoke under
Wine.

Engine code never sees the choice: `Common.h` includes no backend header, only `EngineTypes.h`;
SDL headers are included only in `src/backend/sdl3/` (lint, below).

**The null backend (#755).** `src/backend/null/`, built with `-DMCRF_BACKEND=null` (`make null`,
`build-null/`; native Linux only, never with `MCRF_TEST_HOOKS`), links no SDL, GL or X11
(FreeType stays: engine text measures with it). `NullDevice`'s `Caps` say nothing but textures:
plain textures are handles with a size and no storage (the CPU image is the content), and a
render target, a shader, `read()`, `acquireBackbuffer()` and the composite slot throw
`DeviceError`, so a screenshot, `Sprite(snapshot=)`, a scene transition or `Shader()` raises
RuntimeError naming the missing rasterizer; `submit()` drops the frame. `NullPlatform` cannot open
a window (the run exits 1: "run it with --headless"); a frame loop that draws
(`--headless --run-forever`) and `--screenshot` exit 1 the same way. `NullAudioBackend` plays
sounds made from samples silently and fails audio files (they raise; `warnOnce` says why). 3D
compiles without GL under `MCRF_BACKEND_NULL`. Gate: `tests/integration/null_backend_test.py`
(`make null-test`; an external input of the default suite), run with no `DISPLAY`. It is not a
display-free `--headless` for the default build: that is #767.

**Capability absent versus operation failed (#755, `src/Capability.h`).** A capability a build
lacks degrades where the work can still be done (or is a no-op by nature, such as sound with no
audio device), warns once (`mcrf::warnOnce(capability, what)`) and is queryable (the device's
`Caps`); an explicit request it cannot meet, or an operation that failed, raises.
**`mcrfpy.capabilities` (#732, `src/Capabilities.{h,cpp}`, `PyCapabilities`)** is the Python
view: a singleton with one bool per row (`window_transparent`, `window_borderless`,
`window_always_on_top`, `window_skip_taskbar`, `window_unfocusable`, `window_position`, `desktop_pointer`,
`window_click_through`, `multiple_windows`, `tray`, `global_hotkey`, `global_hotkey_release`,
`rasterizer`, `shaders`, `render_targets`, `audio_device`, `threads`, `processes`), `platform`,
`backend`, `video_driver`, `renderer`, `why(name)` (`""` or `"<name> is not available: <reason>"`)
and `report()`; `mcrogueface --capabilities` prints the report and exits. Values are live
(window rows ask the platform each time: `platform::unsupported(Feature)`). A style request the
platform cannot honour raises `RuntimeError` with exactly `why()`'s text; headless, every window
row is False and styles are stored without raising. A row not built yet is False, "not built yet
(#732)". A new capability is a row in `Capabilities.cpp`'s table and a getter in
`PyCapabilities.cpp`; `window_style_headless_test.py` holds the report, the attributes and `why()`
together. **`mcrfpy.metrics` (#822, `src/PyMetrics.cpp`)** is the same shape for the engine's
counters: ONE table (`ROWS`) makes its live read-only properties and `get_metrics()`'s dict; a
new metric is one row (`tests/unit/metrics_properties_test.py` holds the two together).

**Engine value types (#754, #755).** The value, math and input-enum types are engine
structs in `src/EngineTypes.h`: `mcrf::Vector2f` / `Vector2i` / `Vector2u` (`mcrf::Vector2<T>`),
`FloatRect` / `IntRect` (`mcrf::Rect<T>`), `Color` (with SFML's named colours), `mcrf::Key`
(`mcrf::Key::A`), `mcrf::MouseButton` (`mcrf::MouseButton::Left`), `mcrf::MouseWheel`; fixed-width
integers are `std::uint8_t` and friends. They have the API the engine uses and no more; what they
compute (`Rect::contains`) and how they are laid out is SFML 2.6's, and the input enums keep
SFML 2.6's values (they are `mcrfpy.Key`'s and `mcrfpy.MouseButton`'s, and api/manifest.json's).
The backend converts at its edge: `Sdl3Keys.h` maps SDL key codes to `mcrf::Key` (the letter on
the key, on every platform), `Sdl3Platform.cpp` maps buttons and modifiers; `EngineTypes.h`
static_asserts the values, and `tests/unit/input_parity_test.py` and
`tests/integration/platform_key_table_x11_test.py` (every key from a real X keyboard) pin them.
A new engine use of an API the struct lacks is added to the struct, computing what SFML 2.6
computes. Images, shapes and text are engine-owned too: `mcrf::Image`,
`render::RectShape`/`CircleShape`/`ConvexShape`, `render::text::Font`/`TextLayout` (below).

**Platform (#755).** The window, its events, the clipboard and the real-time input queries are
`src/platform/Platform.h` (`mcrf::platform::Window`, `RawEvent`, `Clipboard`, `createWindow()`,
`clipboard()`, `desktopSize()`, `isKeyPressed()`, `isButtonPressed()`), implemented by
`src/backend/sdl3/Sdl3Platform.cpp` and `src/backend/null/NullPlatform.cpp`. The render device
the same way: `render/DeviceFactory.h` declares `createDevice()`, and the backend defines it
(`Sdl3Device.cpp`, `NullDevice.cpp`); no engine file includes a `backend/` header. Every window
event and every `automation.*` injector builds a `RawEvent` (engine terms: `mcrf::Key`,
`Modifiers` as the backend reported them, wheel delta positive up / right) and hands it to
`GameEngine::routeEvent`, the one front door (#730). Window state goes through
`GameEngine::platformWindow()` (null headless); text crosses as UTF-8 (`setTitleUtf8`,
`WindowDesc::title`; SDL takes UTF-8, #477). Events come from the free
`platform::pollEvent(RawEvent&)` (one queue for every window; `RawEvent::window` is the
platform window's `id()`, 0 when not said), which `GameEngine::windowForEvent` maps to an engine
window id for `routeEvent`. What the SDL3 platform reports: auto-repeats arrive as KeyPressed
and GameEngine reports them as REPEATED (#549); one TextEntered per code point, none for
Backspace, Tab, Enter, Escape or Delete (they are keys; `tests/integration/text_control_chars_test.py`)
and, from SDL's X11 driver, none while Ctrl or Alt is held (#770 owns chords); the wheel is positive up and right,
and a diagonal turn is two events, vertical first; re-creating an open window reconfigures it in
place (#757; `tests/integration/window_recreate_test.py`); vsync is the window's but takes
effect at present (`RenderDevice::present(surface, interval)`: the main window swaps with the
interval its vsync was granted, any other window would swap with 0), and a swap interval the
driver refuses reads back False with one warning; the frame limit is slept out once per frame by
the engine, after every window presented (`GameEngine::paceFrame` ->
`platform::Window::waitForFrameLimit`, the main window's `framerate_limit`; #732 S5a). On the web, keys are read from `#canvas` (it needs the focus; the shells focus
it on mousedown), `vsync` is stored only and `framerate_limit` paces
(`run_wasm_tests.py::framerate_limit`, `run_wasm_key_tests.py::editor_keeps_its_keys`). The
render seam: one device draws every window; a window is a **surface** on it
(`RenderDevice::createSurface(window, offscreen_size)`, a `SurfaceId`; a null window makes an
offscreen surface, the headless backbuffer), and the backend reaches its own window type from
the `platform::Window` (`backend/sdl3/Sdl3Window.h`). Backbuffer calls (`acquireBackbuffer`,
`present`, `readBackbuffer`, `backbufferSize`, `runNative`) and a `render::Frame` name their
surface; a `RenderContext` is made for one. `Platform.h` names no backend type.

**Windows (#731).** What is per window is `mcrf::EngineWindow` (`src/EngineWindow.h`): its
platform window (null headless), surface, `RenderContext`, `WindowInput`, `EngineOverlay`,
`DevTools`, current scene name and scene transition, game resolution and scaling mode, the game
view and its coordinate mappings (`renderSize()`, `gameViewFor()`, `windowToGameCoords()`,
`gameToWindowCoords()`, `updateViewport()`), title, vsync, frame limit and its Python half (the
`mcrfpy.Window` serial and identity pin, the focus callbacks). `GameEngine::windows` holds them
(one, window 0; a second window is #732), found by id, never by index. **Per window (#732 S5a):**
engine code that is per window takes the window (`EngineWindow&`, or the id an event or
`WindowInput` carries): input routing, scene changes and transitions (`changeScene(w, ...)`),
drawing and capture (`drawCurrentScene`, `renderScene`, `captureFrame(w, ...)`). `doFrame` runs
the simulation once (each window's scene updated), then, for every window in id order, its
render, profiler (main window only) and overlay passes (`renderWindow`), then every present, then
one frame-limit sleep. `mainWindow()` is what is truly window 0's: `mcrfpy.window` and
`current_scene`, `--screenshot`, the pacing, the profiler, `get_metrics()`, the keyboard and mouse
modules; `window(id)`, `mainWindow()`, `windowInput(id)`, `overlay(id)`, `devTools(id)`,
`renderContext()`, `platformWindow()` and `sceneName()` read it. Every `automation.*` function
takes `window=` (keyword-only; None is the main window; `tests/unit/automation_window_arg_test.py`).
`mcrfpy.Window` is an identity type (`PyWindow::pyobject_for`, pinned while the engine has the
window); `Window()` raises RuntimeError (#732). `Window.scene` is the window's scene, and
`mcrfpy.current_scene` is exactly `mcrfpy.window.scene` (the module property calls the Window
getter and setter; `PySceneClass::scene_of` / `set_scene_of`). `Window.transition` is its scene
transition in progress, a `SceneTransition(target, duration, elapsed)` snapshot or None, and
`mcrfpy.transition` is the main window's in the same way (`PySceneTransition::of`, #725). GL windows are kept by
`SDL_WindowID`, never by pointer: a window gone before its surface is a `DeviceError`. Gates:
`tests/unit/window_scene_test.py`, `tests/regression/issue_731_window_gone_before_surface_test.py`.
**Window styles (#732, guide `docs/windows.md`):** `Window.borderless`, `transparent`,
`always_on_top`, `skip_taskbar`, `focusable`, `pos`, `visible` / `show()` / `hide()` and the
read-only `work_area`; `mouse.desktop_pos` is the pointer in the same desktop coordinates.
Getters read what the platform applied. `platform::Window` carries them (`WindowDesc` at
creation, setters after, `applied()`); a style the system sets only at creation (`skip_taskbar`;
`transparent` off X11) re-creates the native window in place (`Sdl3Window::recreate`): the
render device is told through `NativeWindowListener` (`nativeWindowGoing` moves the GL context to
a carrier, `nativeWindowReplaced` renames the surface and moves it home), and size, position,
title, grab, vsync and the frame limit survive. Gates: `tests/unit/window_style_headless_test.py`,
`tests/integration/window_style_x11_test.py` (Xvfb, no WM: visual, opaque region, hints, refused
requests, first-present mapping), `window_style_wm_test.py` (marco, picom, xlogo: stacking,
re-creation before and after mapping, live capabilities), `windows_guide_recipes_test.py`.
Wall-clock time is `mcrf::Clock` (`src/EngineClock.h`, `std::chrono::steady_clock`).

### Web Build Constraints

When developing features that must work in WebGL:

**Full audited parity matrix: [docs/web-parity-matrix.md](docs/web-parity-matrix.md)** — the living, per-row desktop↔web matrix with an honest **test-coverage** column (cites the real test, or says `triage: snippet_diff`/`unverified`/`manual only`). Consult it before assuming a feature works on web. The trimmed summary below is only a quick reference:

| Feature | Desktop | Web | Test coverage |
|---------|---------|-----|---------------|
| Audio (WAV, OGG Vorbis, FLAC, MP3) | ✅ Full | ✅ Full | `tests/unit/audio_formats_test.py`; web `run_wasm_tests.py::audio_decode`; heard: manual only |
| Input (Key/MouseButton/mods) | ✅ Letter on the key | ✅ Letter on the key | `tests/unit/input_parity_test.py`, `platform_key_table_x11_test.py`; web `run_wasm_key_tests.py`, `::key_repeat` |
| Web boot / Python / UI / errors | n/a | ✅ Works | `tests/wasm/run_wasm_tests.py` (#239) |
| Dynamic assets | ✅ Filesystem | ⚠️ Preloaded | unverified (build-time invariant) |
| Developer tools (console, editor, explorer) | ✅ Native | ✅ Native | `devtools_*_test.py`, `run_wasm_tests.py::dev_console` (#730) |
| Threading | ✅ Full | ⚠️ Single-threaded | unverified |
| Shaders (custom) | ✅ One dialect | ✅ One dialect; compile error is `ValueError` | `shader_dialect_test.py`, `shaders_guide_recipes_test.py`; web `::shader_dialect`, `::shader_pixels` |
| Text UTF-8 | ✅ Full | ✅ Full | `issue_477_utf8_text_test.py`, `run_wasm_tests.py::utf8_text` (#477) |
| Render targets / pixel scaling / text kerning | ✅ Full | ✅ Same device code (ES 3.0 subset) | desktop: snippet shots; web: `::zoomed_resize`, `::text_baseline`; triage: `tests/wasm/snippet_diff.py`, not a gate |
| TerminalLayer / `Texture.from_font` | ✅ Full | ✅ Layer works; no PTY/processes | `run_wasm_tests.py::terminal_layer` (one small scene; the rest unverified on web) |
| Widgets (`Button`, `TextArea`, `Panel`, `TreeView`, ...) | ✅ Full (experimental) | ⚠️ Same code; clipboard page-local | desktop: `widgets_guide_recipes_test.py` + widget unit tests; web: `run_wasm_tests.py::widgets` (Button / TextInput / TextArea draw, click, type); the rest `unverified` |
| 3D (`Viewport3D`, models, voxels) | ✅ Full (experimental) | ✅ Same device code and shader source | desktop: 3D unit/regression tests + `guide_3d_*`; web `::viewport3d_pixels`; triage: snippet_diff 520-533 (532-533 not yet diffed on web) |
| Frame pacing | ✅ `framerate_limit` + `vsync` | ⚠️ `framerate_limit` paces; `vsync` stored only | `framerate_limit_test.py`; web `::framerate_limit` |
| Window styles (`borderless`, `always_on_top`, `pos`, ...) | ✅ Per platform (`mcrfpy.capabilities`) | ❌ Raise (the canvas is the page's) | `window_style_*_test.py`, `windows_guide_recipes_test.py`; web: unverified |
| Multi-window / free-threading / numpy | ⚠️ Planned | ❌ One canvas; single-threaded | n/a (#732 / #336 / #337) |

### Development Workflow

For iterative Emscripten development:

```bash
source ~/emsdk/emsdk_env.sh
# Configure and build once
make wasm

# Rebuild after code changes (fast)
emmake make -C build-emscripten -j$(nproc)

# Test in browser
make serve
```

### Adding Cross-Platform Features

1. **One render path.** Draw through `RenderContext` (`src/render/`); it runs on GL 3.3 core and
   ES 3.0 alike. A new device feature goes in `Sdl3Device.cpp` using only the ES 3.0 subset
   (`Sdl3GL.h`), and `make shots` (core = ES) is its gate.

2. **Platform differences belong in the backend**, behind `Platform.h`. Use
   `#ifdef __EMSCRIPTEN__` only for what the browser cannot do (processes, threads, files).

3. **A device a build lacks** follows the capability rule (`src/Capability.h`, above).

4. **Test headless mode** for CI compatibility:
   ```bash
   ./mcrogueface --headless --exec ../tests/unit/my_test.py
   ```

5. **Check the web** with `make test-wasm` and, for pixels, `make test-wasm-diff` (a triage
   tool, not a gate: `tests/wasm/README.md`).

### Asset Paths

Emscripten uses a virtual filesystem with preloaded assets:
- Use absolute paths: `/assets/sprite.png`, `/scripts/game.py`
- Engine builds preload the files `cmake/engine_assets.txt` lists, one `--preload-file` each;
  a game project's build preloads its own `assets/` whole (`-DMCRF_ASSETS_DIR=`)
- No runtime file loading from disk

### Playground Mode

The playground build (`-DMCRF_PLAYGROUND=ON`) provides:
- Python REPL widget in browser
- Scene reset capability via `reset_python_environment()`
- Minimal `src/scripts_playground/game.py` with idempotent initialization
- JavaScript interop via `Module.ccall()` to C functions

### Key Files

- `src/backend/sdl3/` - the sdl3 backend: platform, render device, audio, GL context
- `src/render/` - the engine's renderer: context, geometry, text (`render/text/`), images
- `src/platform/Platform.h` - the platform interface the backends implement
- `src/platform/GLContext.cpp` - 3D's GL glue (any current context)
- `src/backend/null/` - the null backend (no window, rasterizer or audio device)
- `src/platform/EmscriptenStubs.cpp` - JavaScript interop functions
- `src/shell.html` - HTML template with REPL widget (`make wasm`, `make playground`)
- `src/shell_game.html` - HTML template of the shipped game (`make wasm-game`)

## Project Architecture

McRogueFace is a C++ game engine with Python scripting support, designed for creating roguelike games. The architecture consists of:

### Core Engine (C++)
- **Entry Point**: `src/main.cpp` initializes the game engine
- **Scene System**: `Scene.h/cpp` manages game states
- **Entity System**: `UIEntity.h/cpp` provides game objects
- **Python Integration**: `McRFPy_API.h/cpp` exposes engine functionality to Python
- **UI Components**: `UIFrame`, `UICaption`, `UISprite`, `UIGrid` for rendering

### Default Script (Python)
- **`src/scripts/game.py`** is the engine's default script: two lines that start the
  **cookbook launcher** (`src/scripts/cookbook/`, #720), on desktop and web alike
  (`/scripts/game.py`, re-run by `reset_python_environment()` and the
  `tests/wasm/run_wasm_tests.py` harness). Everything it runs uses only engine assets
  (`cmake/engine_assets.txt`), so nothing under `src/scripts/cookbook/` may load another file.
- **One list, `src/scripts/cookbook/manifest.txt`** (`kind | category | title | name`), is the
  menu. A `recipe` is `tests/snippets/<name>.py`: the build copies it, unchanged, to
  `scripts/cookbook/recipes/` (`cmake/CookbookRecipes.cmake`; web: one `--preload-file` each),
  so the launcher, the docs site and the snippet suite run one text. Never copy a snippet into
  `src/scripts/` and never edit one to suit the launcher. A `demo` is
  `src/scripts/cookbook/demos/<name>.py`, an interactive script built on `cookbook_widgets/` (in the same directory, so a demo also runs
  on its own: `mcrogueface scripts/cookbook/demos/demo_button.py`; Esc then quits it, under the
  launcher Esc is the launcher's).
  A listed file that is missing, a snippet not stamped `status=ok`, a malformed line or a
  `src/scripts/cookbook/recipes/` directory is a configure error; the manifest is a configure
  dependency, so editing it and running `make` is enough.
- **Running an entry** (`launcher.py`): the file is `exec`'d as `__main__`; a 16 ms watchdog
  timer puts the launcher's bar and its key handler (Esc: back, F1: hide the bar, both always
  consumed; any other key goes to the entry's own `on_key`, whose result is returned) on
  whatever scene the entry makes current. `back()` first makes
  the menu current (the entry's scenes' `on_exit` runs then, still under the entry's exception
  and exit hooks, so a raise or `sys.exit()` there is reported in the menu, not fatal), then
  stops every timer and animation that is left (including ones `on_exit` started), stops every
  source in `mcrfpy.audio.playing` that was not playing before the entry started (#725),
  restores `EngineState` and unregisters the entry's scenes. The directory of the entry is put
  first on `sys.path`, as for a main script (#452), and the modules it imported from there are
  dropped when it ends.
  An entry that has made no scene current is reported as broken as soon as nothing it started
  could still do it: no transition (`mcrfpy.transition`, #725), timer, animation, tray or thread of
  its own. Until then the menu says "Starting ... (Esc cancels)", for as long as it takes.
  While an entry runs, `mcrfpy.config.exit_on_exception` is off and `sys.excepthook` is the
  launcher's (a callback that raises is reported in the menu and on stderr, and the entry is
  stopped), and `sys.exit` / `mcrfpy.exit` are replaced so that an entry's own "quit" returns
  to the menu. Esc and F1 are always the launcher's: an entry cannot consume them (a demo's own
  Esc handling only works when it runs on its own). The launcher's handler is the entry scene's
  `on_key`, which runs before the scene's focused drawable (#730), and it returns `True` for Esc
  and F1, so an entry's focused widget never sees them either; any other key returns the entry's
  own `on_key` result. (A focused developer tool is above every scene: it takes Esc, F1 and
  every other key before the launcher, `devtools_launcher_test.py`.) `EngineState` restores the writable
  attributes of `mcrfpy.window`, `mcrfpy` and `mcrfpy.mouse` (and the random seed); every
  one is either tracked or in `EngineState.UNTRACKED` with its reason, which the launcher
  test enforces, so a new engine setting forces a decision. Threads an entry started cannot be
  stopped and are not tracked.
- **Gates**: `tests/integration/cookbook_launcher_test.py` runs EVERY entry through the menu
  (Enter, 30 frames, a frame that is not blank and not the menu's, Esc, nothing left behind),
  plus misbehaving entries (raising, `sys.exit`, raising `on_exit`, a 3 s transition);
  `cookbook_audio_test.py` re-runs itself with `--audio-on` and requires Esc to stop the audio an entry started, held or not, and no other;
  `cookbook_demos_standalone_test.py` runs every demo as a main script with `--screenshot`; `cookbook_demos_test.py` asserts a real interaction per demo;
  `cookbook_manifest_test.py` holds the build's `recipes/` to the manifest byte for byte;
  `cookbook_launcher_focus_test.py` keeps Esc and F1 from an entry's focused widget;
  `mcrf_project_test.py` checks `init` and `dist` give a game none of this.
  `MCRF_COOKBOOK_SHOTS=<dir>` makes the launcher test save every entry as a PNG: look at them
  after changing the menu or the manifest.
- Games live outside the engine tree as `mcrf_project` projects. Crypt of Sokoban, the old
  default game, is its own repository since #703 (built with `mcrogueface -m mcrf_project dist`).

### Key Python API (`mcrfpy` module)
The C++ engine exposes these primary functions to Python:
- Scene Management: `Scene("name")` object with `scene.on_key` for keyboard events
- Entity Creation: `Entity()` with position and sprite properties
- Grid Management: `Grid()` for tilemap rendering with cell callbacks
- Input Handling: `scene.on_key = handler` receives `(Key, InputState)` enums
- Audio: `createSoundBuffer()`, `playSound()`, `setVolume()`
- Timers: `Timer("name", callback, interval)` object for event scheduling

## Development Workflow

### Running the Game
After building, the executable expects:
- `assets/` directory with sprites, fonts, and audio
- `scripts/` directory with Python game files
- Python 3.15 shared libraries in `./lib/`

### Writing Game Logic
- Don't edit `build/scripts/`: the post-build step copies `src/scripts/` over it on every relink.
- Run your own script, `./mcrogueface path/to/game.py` (its directory is `sys.path[0]`, #452),
  or make an `mcrf_project` project (`mcrogueface -m mcrf_project init`).

### Adding New Features
1. C++ API additions go in `src/McRFPy_API.cpp`
2. Expose to Python using the existing binding pattern
3. Update Python scripts to use new functionality

## Testing

### Test Suite Structure

The `tests/` directory contains the comprehensive test suite:

```
tests/
├── run_tests.py          # Test runner - executes all tests, ends only hangs (hang_watch.py)
├── unit/                 # Unit tests for individual components (105+ tests)
├── integration/          # Integration tests for system interactions
├── regression/           # Bug regression tests (issue_XX_*.py)
├── benchmarks/           # Performance benchmarks
├── demo/                 # Feature demonstration system
│   ├── demo_main.py      # Interactive demo runner
│   ├── screens/          # Per-feature demo screens
│   └── screenshots/      # Generated demo screenshots
└── notes/                # Analysis files and documentation
```

### Running Tests

```bash
# Run the full test suite (from tests/ directory). Drawing needs a display even with
# --headless (the GL context is made at startup when there is one, and drawing raises
# RuntimeError with none, #451); the runner sets SDL_AUDIO_DRIVER=dummy, SDL's stand-in for an
# audio device. A test run by hand needs SDL_AUDIO_DRIVER=dummy only on a machine with no audio device.
cd tests && xvfb-run -a -s "-noreset" python3 run_tests.py

# Parallel (-j N: N workers, each on its own private Xvfb, never the inherited DISPLAY; tests/packaging/
# runs serially afterwards). No outer xvfb-run needed. --shard i/n splits the list across CI jobs.
cd tests && python3 run_tests.py -j 8 [--shard 1/2]

# From the project root: the suite, then the shots; or the shots alone. `make shots` renders every
# snippet on an OpenGL 3.3 core and an OpenGL ES 3.0 context and requires the two byte-identical;
# SHOT_BASE=<dir> also compares the core run with a baseline directory.
make test
make shots [SHOT_BASE=<dir>]

# Run a specific test
cd build && ./mcrogueface --headless --exec ../tests/unit/some_test.py

# Run the demo system interactively
cd build && ./mcrogueface ../tests/demo/demo_main.py

# Generate demo screenshots (headless)
cd build && ./mcrogueface --headless --exec ../tests/demo/demo_main.py
```

**Test hooks (#730).** Native-only paths (overlay widgets, the native explorer model) are driven
through `_mcrf_testhooks` (`src/testhooks/`), a separate built-in module that exists only in a
build configured with `-DMCRF_TEST_HOOKS=ON`: `make debug` / `asan` / `tsan` have it, `make hooks`
is a Release build with it (`build-hooks/`; `make hooks-test` runs the suite on it). It is not in
`mcrfpy`, and a default build has no trace of it. `run_tests.py` finds a test that imports it by
its source and reports it as SKIP on a build without the hooks (FAIL with `--no-skip`), never a
pass. `runtime.check_no_test_hooks` makes `package-engine`, `dist` and `web_archive()` refuse a
hooks build. Never add a testing entry point to `mcrfpy` itself.

### Reading Tests as Examples

**IMPORTANT**: Before implementing a feature or fixing a bug, check existing tests for API usage examples:

- `tests/unit/` - Shows correct usage of individual mcrfpy classes and functions
- `tests/demo/screens/` - Complete working examples of UI components
- `tests/regression/` - Documents edge cases and bug scenarios

Example: To understand Animation API:
```bash
grep -r "Animation" tests/unit/
cat tests/demo/screens/animation_demo.py
```

### Writing Tests

**Always write tests when adding features or fixing bugs:**

1. **For new features**: Create `tests/unit/feature_name_test.py`
2. **For bug fixes**: Create `tests/regression/issue_XX_description_test.py`
3. **For demos**: Add to `tests/demo/screens/` if it showcases a feature

### Quick Testing Commands
```bash
# Test headless mode with inline Python
cd build
./mcrogueface --headless -c "import mcrfpy; print('Headless test')"

# Run specific test with output
./mcrogueface --headless --exec ../tests/unit/my_test.py 2>&1
```

## Common Development Tasks

### Compiling McRogueFace

See the [Build System](#build-system) section above for comprehensive build instructions.

```bash
# Quick reference (run from project root!)
make                # Linux build
make windows        # Windows cross-compile
make clean && make  # Full rebuild
```

### Profiling the Engine (native C++)

For diagnosing/validating C++ hot-path work, use the dedicated profiling build. The
default Release build keeps frame pointers (#421, PEP 831: `MCRF_FRAME_POINTERS=ON`, about
1% cost), so `perf --call-graph fp` unwinds it end to end, but it has no DWARF, so it
can't be line-annotated. Python frames get names via `sys.activate_stack_trampoline("perf")`.
See [docs/profiling.md](docs/profiling.md) for the full workflow. Quick version:

```bash
make profile                                    # build-profile/ : RelWithDebInfo + frame pointers
make callgrind SCRIPT=tests/benchmarks/foo.py   # deterministic instruction counts, no perms needed
callgrind_annotate build-profile/callgrind.out | head -60
```

Callgrind is deterministic (exact `Ir` counts + source line attribution) — ideal for
A/B-validating optimizations like #331/#342. `perf record --call-graph fp` gives
wall-clock sampling but needs `sudo sysctl kernel.perf_event_paranoid=1` first.

### Running and Capturing Output
```bash
# Run with timeout and capture output
cd build
timeout 5 ./mcrogueface 2>&1 | tee output.log

# Run in background and kill after delay
./mcrogueface > output.txt 2>&1 & PID=$!; sleep 3; kill $PID 2>/dev/null

# Just capture first N lines (useful for crashes)
./mcrogueface 2>&1 | head -50
```

### Debugging with GDB
```bash
# Interactive debugging
gdb ./mcrogueface
(gdb) run
(gdb) bt  # backtrace after crash

# Batch mode debugging (non-interactive)
gdb -batch -ex run -ex where -ex quit ./mcrogueface 2>&1

# Get just the backtrace after a crash
gdb -batch -ex "run" -ex "bt" ./mcrogueface 2>&1 | head -50

# Debug with specific commands
echo -e "run\nbt 5\nquit\ny" | gdb ./mcrogueface 2>&1
```

### Testing Different Python Scripts
```bash
# With no script, the engine runs scripts/game.py (build/scripts/ is a copy of src/scripts/,
# overwritten on every relink: never edit it). Run another script instead:
cd build
./mcrogueface ../path/to/my_test_script.py          # windowed; its dir is sys.path[0]
./mcrogueface --headless --exec ../tests/unit/my_test.py
./mcrogueface --headless -c 'import mcrfpy; print("Test")'
```

### Understanding Key Macros and Patterns

#### Binding recipes live in `src/PyWrap.h` (#369, #430, #436)

**Never hand-roll a CPython recipe that `PyWrap.h` already provides.** A fresh wrapper for
an object that already has one breaks identity (`x.parent is x.parent` -> False) and
downgrades a Python subclass to its base type; the other recipes below each produced leaks.

```cpp
// Returning a C++ object to Python: the live wrapper if one exists, else a new
// registered one. New reference; None for nullptr.
mcrf::to_python(drawable_or_entity_or_griddata_shared_ptr);
Foo::pyobject_for(shared_ptr)          // every other identity type has one, built on
                                       // mcrf::cached_wrapper<Obj>(serial, type, fill)
// tp_init of an identity type: make the user's object THE wrapper.
if (mcrf::register_wrapper(self->data->serial_number, (PyObject*)self) < 0) return -1;
mcrf::live_wrapper(serial) / mcrf::unregister_wrapper(serial)   // never PythonObjectCache::
// Vector arguments: never PyVector::from_arg() (new reference) in a setter.
mcrf::Vector2f v; if (!mcrf::to_vector2f(value, v, "pos")) return -1;
// Color values (#450): every write to a Color -- setter, ctor kwarg, item, method arg,
// animate target -- goes through PyColor::to_color, which is exactly Color(value): a Color
// or an (r, g, b[, a]) int tuple in 0-255, or a colour string (#458: "red", "Dark Green",
// "#f00"; table generated by tools/generate_color_table.py into src/ColorNameTable.h),
// else the same exception. Never clamp, wrap or
// default inside it; an optional arg checks for None itself. (fromPy/from_arg are gone.)
mcrf::Color c; if (!PyColor::to_color(value, c)) return -1;
// Text (#477): every std::string of text is UTF-8, regardless of locale (as in Python
// 3.15). Drawn text is a render::text::TextLayout, which takes and gives back the UTF-8
// bytes and decodes them in one place (mcrf::utf8::next_codepoint, src/Utf8.h); the
// terminal and atlas glyph loops walk code points the same way. Window titles and the
// clipboard take UTF-8, as SDL does.
label.setString(s);  std::string s = label.string();   // UTF-8 both ways (#755)
// New references handed to non-stealing calls:
mcrf::dict_steal(d, "fps", PyLong_FromLong(fps));      // steals; fails cleanly on nullptr
_click(self, mcrf::PyRef(PyTuple_New(0)).get(), kw);  // PyRef owns it for the expression
```

To make a new type cacheable: give it weakref support (`weakreflist` +
`tp_weaklistoffset`, cleared in `tp_dealloc`), a `uint64_t` serial on the C++ object (or,
for a view such as a collection, on its owner: `UIDrawable::children_serial`,
`GridData::entities_serial`), `unregister_wrapper()` where that owner dies, and one
`pyobject_for()` on `cached_wrapper`. `tp_alloc`'d structs are zero-filled, not
constructed: placement-new C++ members in the fill lambda and destroy them in `tp_dealloc`.

**Identity pin (#436, #443).** An object's live Python wrapper (plain or subclass) is kept
alive exactly while a C++ container owns the object, via an `mcrf::PyIdentityPin` synced in ONE
choke point per kind: `UIDrawable::updatePyIdentityPin()` (from `setParent()/setParentScene()`),
`UIEntity::syncIdentityPin()` (from `setGrid()`), `Entity3D::syncIdentityPin()` (from
`setViewport()`), `GridLayer::syncIdentityPin()` (from `GridData::attachLayer()/removeLayer()`,
#651). The converters call the same function, so a wrapper made later for a contained
object is pinned too. An object attached from C++ has no wrapper, and is not pinned, until
Python first touches it.
Never read the pin as "the wrapper" (it has no getter); use `to_python()`. An entity's grid
back-reference is a `weak_ptr` (`getGrid()`), so dropping a grid frees it and its entities; a
layer wrapper's `grid` is a `weak_ptr` too (#651), and `GridLayer::parent_grid` says where it is.

**Membership (#442, #447, #438).** A drawable has one parent, an entity one grid, an
`Entity3D` one viewport, each at most once. Every add *moves*: out of the old collection, or
out of the old slot in the same one. One choke point per kind: drawables detach with
`UIDrawable::removeFromParent()` and are cycle-checked first with `UIDrawable::canAdopt()`
(`can_link()` inside `UICollection`), before anything is mutated; entities go through
`UIEntity::moveToGrid(grid, index)` (built on `removeFromGrid()`), and Entity3D through
`moveToViewport()` (built on `removeFromViewport()`). Never push onto a children/`entities`
vector by hand. `[i] = x` replaces the element at `i` before `x` leaves its old slot; slice
assignment builds the result list and commits it once; a value list naming one object twice
raises `ValueError`. Membership changes repaint: `UIEntity::setGrid()` marks the old and new
grid dirty (#446).

**Render invalidation (#427, #446).** `GridData::markDirty()` / `markCompositeDirty()` are the
only writers of `content_generation`: they also mark every registered view, which walks up to
any `cache_subtree` ancestor. Layer edits reach them through `GridLayer::notifyGrid()`, layer
add/remove through `GridData::attachLayer()` / `removeLayer()`, and `GridLayer::setZIndex()`
also sets `layers_need_sort`. Bumping the counter directly repaints the view but not a caching
parent.

**GC ownership (#441).** A wrapper's `tp_traverse` may report the Python objects held inside
its C++ object (callbacks, children's pins, a cached wrapper) only when it owns that object
exclusively: `mcrf::owns_exclusively(use_count, keepers)`, where keepers are other owners that
hold the wrapper (its pin's container, a view caching its GridData wrapper). `tp_clear` applies
the same test. Reporting a co-owned object's callback let the GC wipe a closure a scene still
calls (segfault); clearing it dropped live handlers; reporting nothing leaked every cycle
through a pin. Drawables use `UIDrawable::traverseWrapper/clearWrapper` and extend
`traverseOwned()/clearOwned()`; owners of children/entities descend via `traverseChildren`.
Pinning plain wrappers too (#443) is what makes this complete: otherwise a contained object
with a live wrapper has two owners, and neither may report its callbacks.

**Textures and images (#755).** `mcrf::Image` (`src/render/Image.h`) is THE CPU image: RGBA8,
top-left origin, decoded and encoded with stb_image / stb_image_write (`src/render/stb/`, the
versions and call pattern of SFML 2.6), so pixels and saved files (screenshots included) are
byte-stable (`tests/unit/image_codec_test.py` pins the digests). A
`PyTexture` owns its pixels (`pixelImage()`, the #515 mirror: every texture has one) and a
`render::Texture` (`src/render/Texture.h`), an RAII device handle. **Device calls are made on the
device thread** (the one that created the engine; debug builds abort otherwise,
`assertDeviceThread`): a texture made there uploads at once; one made under `mcrfpy.lock()` on
another thread keeps its pixels and uploads at its first draw (`PyTexture::handle()`, lazy
realise), and one released on another thread, or on the device thread while a recorded draw
still names it (deferred frames, below), is queued and destroyed later (`collectReleased`, which takes
shaders too, at the start of a frame and after every submit). So code that may run on another thread (constructors, setters) never
calls `handle()` or `nativeTexture()`; `PyTexture::sprite()` returns a `render::Sprite`, which
holds no texture: the draw names it (`sprite.draw(ctx, ptex->handle())`).
Readbacks inside a render are `ctx.read(handle, rect)` (submits first; null handle: the
backbuffer), else `RenderDevice::read(handle, rect)` and `readBackbuffer()`; 3D samples a texture by
`PyTexture::nativeTexture()`. Gates: `tests/regression/issue_755_texture_background_thread_test.py`,
`issue_755_texture_release_thread_test.py`.

**Shapes and geometry (#755).** `src/render/Geometry.h` is the engine's tessellation, ported from
SFML 2.6 `sf::Shape` operation for operation (fan centre, mitred outline normals, point order,
texture coordinates, `getLocalBounds`/`getGlobalBounds`, `sf::Transformable::getTransform`):
the vertices and bounds are bit-identical to SFML's and the pixels byte-identical. `geom::`
has the free functions (`tessellate`, `placement`, `transformRect`, `bounds`, `rectPoint`,
`circlePoint`, `fanToList`, `stripToList`, which keep OpenGL's vertex order); `RectShape`,
`CircleShape` and `ConvexShape` are retained shapes with SFML's setters and defaults, rebuilt
lazily, drawn with `shape.draw(ctx)` or `shape.draw(ctx, states)` (the transform pushed on the
context, combined as `sf::Transform` combines). Geometry kept in parent coordinates is drawn
under `UIDrawable::drawAffine(offset)`; `localToParent()` is a `render::Affine2D` too (both
combined step for step as `sf::Transform` combines). Hit-testing never asks a shape: it
is `containsLocal()` / `localBounds()` per drawable (#692).

**Textured batches (#755).** Sprites, entities, particles, tile/colour layer chunks, the
TerminalLayer (chunks, fallback, cursor), the scene transition and the Viewport3D blit draw
through `RenderContext` with device texture handles (`PyTexture::handle()`): vertex lists with
`ctx.draw(verts, handle, pipeline)` (`render::Vertex` is `sf::Vertex`'s layout; scratch buffers
are `std::vector<render::Vertex>`), quads with `render::Sprite` (`sf::Sprite`'s vertices, drawn by
`ctx.drawSmallStrip`, which transforms a draw of 4 vertices or fewer on the CPU as SFML 2.6's vertex
cache does, so the pixels are `sf::Sprite`'s). Blends are `render::Blend` (`CachePaint` and
`Premultiplied` are defined in the backend only). A texture written by native GL (the 3D FBO's
colour attachment) is created with `Origin::BottomLeft`, and the device turns its texture
coordinates. 3D's raw GL runs in `ctx.runNative(...)`: the device submits first, and afterwards
re-establishes all the GL state it relies on (every pass sets its own state; nothing is saved or
restored, #583). Text is glyph quads on a page (below). A user `Shader` is a device shader in the
draw's `Pipeline` (below). **Transform stack:** every
context draw is transformed by `ctx.transform()`; a pass starts its own stack at identity.
Leaf geometry pushes its own placement. `render(offset, ctx)` draws in its parent's space
(#812): a container whose placement is a pure translation adds it to its children's `offset`
(no push, so such scenes are byte-identical to before); one with a linear part (rotation,
scale) pushes `translate(offset) * localToParent()` around its children's `render()` calls
(`UIDrawable::enterChildSpace`; GridView children at `zoom != 1` are drawn under
`scale(zoom) * translate(-camera)`). Since a pass starts at identity, a pass that draws
parent-space content (the Frame's opacity group) carries `ctx.transform()` into it explicitly;
a box-sized cache pass draws children at identity and its composite carries the placement.
Children turn with their parent on every path; to keep one upright, it is a sibling.

**Render targets and passes (#755).** Everything drawn offscreen is a `render::Target`
(`src/render/Texture.h`: an RAII device texture with `render_target`, made on the device thread
by `Target::create(size)`, which throws `DeviceError`): the Frame cache (`cache_subtree`,
`clip_children`, a shader), the GridView raster and its rotation target, layer and terminal
chunks, the screenshot target, `Sprite(snapshot=)` and the scene transition's two snapshots
(made again when the game resolution changed). Drawing into one is a pass:
`ctx.beginPass(target, clear, view)` (`clear` is an optional colour: nullopt loads what is
there) or `ctx.beginBackbufferPass(clear, view)`; passes nest (LIFO), each has its own
transform stack, and closing a nested pass on another target restores the outer one's view.
`ctx.pushView(view)` changes the view of the current pass for a scope (the opacity group
composites under `View::pixels(size)`). Views are `render::View` (world rectangle + pixel
viewport, `src/render/RenderTypes.h`): `GameEngine::gameViewFor(size)` is the
letterboxed game view, `EngineOverlay::view()` the window-pixel one, and `src/ViewMapping.h`
maps pixels and coordinates through either. A composite draws the target's texture
(`render::Sprite` + `target.handle()`, `Blend::Premultiplied`): a render target is stored
bottom-up by GL and read and sampled top-left first. Per-draw scratch targets come from `ctx.transient(size)`, lent
for the rest of the outermost pass (two shader draws in one frame get two), pooled by exact size
and destroyed after 240 idle frames: the opacity group and the Sprite/Caption shader
intermediates use it. Gates: `tests/unit/render_targets_probe_test.py` (hooks build) and the
snippet shots.

**Alpha through the frame (#732 S2).** Every frame is premultiplied RGBA: the blends'
alpha factors are `(ONE, ONE_MINUS_SRC_ALPHA)` (`Blend::Add`'s are `(ONE, ONE)`, alpha summed
and clamped; `blendFactors`), every offscreen target is
cleared `Transparent` and composited `Blend::Premultiplied`, 3D's FBO is premultiplied. A frame
starts from `EngineWindow::clearColor()`: opaque black, or `(0, 0, 0, 0)` for a `transparent`
window (the frame pass, a capture, a transition's snapshots; the letterbox bars are that clear).
Snapshots a transition drew over a transparent clear are composited premultiplied
(`SceneTransition::start(..., premultiplied)` records the window's `transparent` when they are
drawn; `render()` uses it, whatever the window is by then); an opaque window's keep the straight
draw and its bytes. A capture of a transparent window is unpremultiplied (`Image::unpremultiply`) before
it is saved or returned; `_mcrf_testhooks.window_pixels()` returns the frame's own bytes. A new
drawing path must keep the frame premultiplied (no channel above alpha): gates
`tests/unit/window_alpha_test.py` (hooks build, every path), `window_alpha_x11_test.py` (the
X window's pixels = the hook's bytes; picom's composite over a backdrop).

**Deferred frames (#755).** `RenderContext` records; the device draws later. Every draw
copies its vertices into the context's `render::Frame` (uniform spans are offsets into its
arena, resolved by the device), and `RenderDevice::submit(frame)` runs it when the OUTERMOST pass
closes (each of a frame's backbuffer passes, a capture, a snapshot) or at `ctx.flush()`. So
until then a draw has not happened, and everything it names must hold still: (1) a Frame's
passes never nest: a scope with another opened inside it is split into segments (the outer one
ends when the inner opens and resumes, no clear, its own view, when it closes), so passes run
in the order immediate mode drew them: post-order, and a target drawn, sampled and drawn again
in one frame or a `pushView` behave as before; transients stay lent until after the submit. (2)
A texture, target or shader released on the device thread while a recorded command names it is
queued and destroyed after the submit. Recorded uses are per `RenderContext` (#731: one per
window): each notes what its unsubmitted commands name and its passes write (a backbuffer by
`SurfaceId`), and forgets only its own at its submit; a release waits until NO live context names
the handle (`RenderContext::recordedUse` and friends, statics over every context; the registry in
`src/render/Texture.cpp`). (3) Never `upload()` into a texture a recorded command samples (debug builds abort,
`assertNotRecorded`): the glyph cache gives such a page a new texture and lets the old one live
until the submit (`GlyphCache::texture`), which is also what keeps a page that grows mid-frame
correct for the draws recorded against its old size. (4) Read inside a render with
`ctx.read()`, which submits first (debug builds abort a device read of a target whose pass is
not submitted). (5) `ctx.runNative()` (3D) submits first and runs at once, so its output
precedes the composite recorded after it. (6) Record on the device thread only (debug builds
abort). Errors a caller can cause are thrown at the draw or pass (uniform spans, the headless
backbuffer via `acquireBackbuffer()`); a failure inside `submit()`, which runs in a pass scope's
destructor, is an internal error. The device draws each command as immediate mode would (its
transform, the 6-vertex quad as a strip). Merging draws
(CPU pre-transform, one draw per run of one texture and pipeline) was measured and left out:
on Mesa llvmpipe (what the suite and Xvfb run on) it made text 49% slower (Ir +57%), fog-of-war
9.5% faster (Ir -4.5%) and entities and shaders no faster (`tests/benchmarks/render_batch_bench.py`;
recording itself costs 0-2% Ir against immediate mode). Revisit on a real GPU, where
draw calls cost more. Gate: `tests/unit/render_deferred_probe_test.py`
(hooks build).

**Rendering is on the device thread (#755).** Screenshots, `Window.screenshot()`,
`Sprite(snapshot=)` and a scene transition's snapshots render, so they run on the main thread.
From a thread that holds `mcrfpy.lock()`, `GameEngine::runOnDeviceThread()` posts the work to
the main thread, which runs it in the lock's window (`parkForLockHolders`, both frame paths)
while the holder waits, and hands back its result or exception; a thread without the lock (and
a background clock owner, #411) gets a `RuntimeError` naming `mcrfpy.lock()`. The holder already
has the lock, so the main thread is parked and cannot be waiting on it: no deadlock. Gate:
`tests/regression/issue_755_offthread_capture_test.py`.

**Shaders and uniforms (#755).** A `Shader` (`PyShaderObject::program`) is a
`render::Shader` (`src/render/Texture.h`): an RAII device handle made by
`RenderDevice::createShader(source)`, which throws `ShaderError` with the info log (that text is
`Shader()`'s `ValueError`). It is compiled on the device thread: `Shader()` goes through
`runOnDeviceThread`, so a `mcrfpy.lock()` holder's compile (and its error) works and a thread
without the lock gets the `RuntimeError`; it is released like a texture (queued off the device
thread). A device without `caps().shaders` makes `Shader()` raise. A draw names the program in
its `Pipeline{shader, blend}` and passes a `UniformSpan`, a snapshot copied into the frame's arena
by `ctx.uniforms(...)` (valid until the outermost pass closes); the device applies it at that
draw, in order, a later value of a name winning. Nothing writes uniforms into a program between
draws: `PyShader::drawUniforms(ctx, shader, resolution, collection)` builds every draw's snapshot
-- the shader's `set_uniform` values (kept on the `PyShaderObject`), then the engine's (`time`,
`delta_time`, `resolution`, `mouse`), then the drawable's `UniformCollection::snapshot()` (bindings
evaluated there) -- and the draw passes it (`sprite.draw(ctx, tex, affine, pipeline, span)`). A
`render::Uniform` is an interned name (`internUniform`) plus 1-4 floats, which is every kind a user
uniform has; the one sampler is not a uniform: the device binds the draw's texture (unit 0) to the
dialect's sampler. **One engine dialect (#731, `src/render/ShaderDialect.h`, user page
`docs/shaders.md`):** the user reads `mcrf_texture`, `mcrf_uv` (y is 1 at the top) and
`mcrf_color` and writes `mcrf_out`; each device prepends its own prologue declaring them, ending in
a `#line` that keeps the log's line numbers the user's (`#version 330 core`, or `#version 300 es`
with `precision highp float;` and `precision highp sampler2D;` on an ES context, then the four declarations and `#line 1`). The
language is the common subset of GLSL 3.30 and GLSL ES 3.00; the `MCRF_GL=es` shot run and
`run_wasm_tests.py::shader_dialect` / `::shader_pixels` hold the ES side. A compile error is a
`ValueError` on the web too (the web build compiles with `-fexceptions`, #769). `PyShader::init` refuses an old
construct (`gl_FragColor`, `gl_TexCoord`, `gl_Color`, `texture2D`, `sampler2D texture`,
`#version`) with a `ValueError` before compiling (`oldShaderConstruct`): never translate one.
`caps().shader_dialect` is `"mcrf-glsl-1"` (`""` on the null device), a name only; Python cannot
read it. Uniform locations are cached per program (`Sdl3Device.cpp`, `Program::locations`).
Gates: `tests/regression/issue_755_shader_uniforms_test.py`, `tests/unit/shader_dialect_test.py`,
`tests/integration/shaders_guide_recipes_test.py` and `tests/unit/render_shaders_probe_test.py`
(hooks build).

**Text (#755).** The engine draws its own text, desktop and web: `src/render/text/`, ported
from SFML 2.6 (`sfml-port` in THIRD_PARTY_LICENSES.md). A `Font` (`render/text/Font.h`) is one
FreeType face, its stroker and a `GlyphCache`; `PyFont` owns the one Font of a `mcrfpy.Font`, and
its metrics (#478) and `Texture.from_font` read that face. A glyph is rasterised as `sf::Font`
does it and packed into its character size's page exactly as SFML packs it (the page bytes, and
so the pixels, are SFML's; a page's contents depend on the order glyphs are first asked for, so
layout runs at the moments `sf::Text` runs it: lazily, on a bounds query or a draw). Pages are
`mcrf::Image`s filled on the CPU; `GlyphCache::texture()` makes or updates the page's
`render::Texture` only when it is drawn, on the device thread. A `TextLayout` is `sf::Text`
without `sf::Transformable`: string (UTF-8), size, outline, letter and line spacing, colours; its
glyph and outline quads, `localBounds()`, `globalBounds(placement)`, `findCharacterPos()` and
`advance()` are computed on the CPU, so a Caption is made and measured with no display (#451) and
no device. `draw(ctx, placement)` pushes the placement and draws the outline quads, then the fill
quads, with `ctx.drawList` (a quad list never takes the small-strip CPU path, which would change
a one-glyph text's pixels). The owner keeps the placement (Caption: `textPlacement()`, its
position and baseline shift; a widget label: its rounded position). There is no italic, bold or
underline. Gates: `tests/regression/issue_755_text_no_display_test.py`, the snippet shots.

**Audio ownership (#440, #406, #400).** `src/Audio.h` owns playback. A playing `Sound` or
`Music` is retained by `mcrf::audio` until it stops (swept once per frame), which is what
makes `Sound(...).play()` work without a held reference. `mcrfpy.audio` (`src/PyAudio.*`, #725)
is Python's way to those: `playing` (a tuple of THE wrappers, from `PySound`/`PyMusic::pyobject_for`)
and `stop_all()` (which also stops paused ones, and sweeps). A paused source is not retained, so
a paused orphan is freed; nothing stops audio implicitly (a scene change does not). Device resources are backend
objects (`audio::Buffer`, `Voice`, `Stream`, `src/audio/AudioBackend.h`, #755) made by
`mcrf::audio::backend()`: the platform backend while `mcrf::audio::enabled()`, otherwise the
null device (`src/audio/NullAudio.cpp`), whose silent objects behave the same with no device (so
code never asks whether audio is on). Only `src/backend/sdl3/Sdl3Audio.cpp` names SDL_mixer.
File functions and Buffers need `MIX_Init()` only, which opens no device and starts no thread
(#406); the device is one `MIX_Mixer`, opened by the first Voice or Stream and destroyed with
the last. With no playback device it warns once and every Voice and Stream is silent. Decoders
are SDL_mixer's own (WAV, stb_vorbis, dr_flac, dr_mp3), the same on every platform; a file whose
length is infinite (an OGG with loop tags, #772) is refused. `Sound.pitch` is 0.01..100. Voices
and Streams live in an `mcrf::audio::Source`, so that `shutdown()` (part of the exit teardown
below) can swap them for silent ones and close the device before `exit()`. A Buffer must
outlive its Voices. Never hold a device object anywhere else (#400). Gates:
`tests/unit/audio_formats_test.py`, `sound_pitch_live_test.py`, `music_duration_position_test.py`,
`tests/regression/issue_440_audio_voices_test.py`, `tests/unit/audio_playing_test.py`,
`run_wasm_tests.py::audio_decode`.

**Exit teardown (#468).** Every Python reference the engine holds is released by ONE
function, `McRFPy_API::release_python_references()`, registered with `atexit` when mcrfpy
is created, so every exit path reaches it (`api_shutdown()`'s `Py_Finalize`, and
`sys.exit()`, which finalizes inside `PyErr_Print()`), after non-daemon threads are joined
and before CPython clears anything. A new engine-held reference (a static, a registry, an
owner in `GameEngine`) must be released there. It also takes back the vectors children
views share with their owners (`UICollection::release_view`), so cycles through module
globals become visible to the GC; `Timer` and `Animation` wrappers report their callback
when they alone own the object. Never reset `weakreflist` in `tp_init`: a re-run
`__init__` orphans the wrapper cache's weak reference. Guard a destructor's DECREF with
`mcrf::python_alive()`, never `Py_IsInitialized()`: CPython clears that before its final
GC and module clearing, so the old guards skipped every release made during finalization.
Gate: `tests/regression/issue_468_exit_teardown_test.py` (markers on every exit path, and
no LSan report under `make asan-test`).

**`sys.exit()` in a callback (#557).** It must not finalize under the frame loop's live
frames. Every error path of a user callback that runs inside `doFrame()`/`runSimFrame()` --
this includes `PyErr_WarnEx`, which can run a user `warnings` hook -- goes through
`mcrf::print_callback_exception()` / `print_callback_error()`, never a bare `PyErr_Print()`
(a bare one is right only for an engine-side failure that user code cannot cause, such as
building a callback's argument). Inside a frame that records the `SystemExit`
(`McRFPy_API::deferCallbackError`, which also records other exceptions, #569 below; outside a frame it still exits on the spot, as before) and:
- **stops**: the rest of the frame (`exitPending()` checkpoints between the phases of
  `doFrame`/`runSimFrame`), further timers and the timer's catch-up loop, animation
  callbacks, the remaining queued input events in `sUserInput`, the rest of a hover walk,
  the remaining entities in `Grid.step`, `advance()`'s further frames;
- **unwinds**, and the exit happens at the top: `step()`/`advance()`, and the bindings that
  dispatch synchronously for their caller (`Grid.step`, `Scene.activate()`, the
  `current_scene` setter; helper `McRFPy_API::propagatePendingExit()`), re-raise the
  `SystemExit` into the caller's Python code, where it propagates like any raise; the windowed
  loop calls `GameEngine::exitForPendingSystemExit()`. Code, stderr text and `atexit`/#468
  order are those of a top-level `sys.exit()`; under `-i` CPython prints it and carries on, so
  does this (never `_Exit` on a user-reachable path);
- **may still run**: the remainder of the callback that dispatched through something that
  does not re-raise (`automation.*` event injection, and any other binding not listed above) -- it
  finishes, then the frame unwinds -- and callbacks already past their checkpoint. A new
  frame phase or dispatch loop needs an `exitPending()` check, and a new synchronous binding
  that dispatches callbacks should end with `propagatePendingExit()`.
A `SystemExit` re-raised out of `step()` on a background thread that drives the clock (#411)
ends only that thread (Python's rule for `SystemExit` off the main thread); it does not exit
the process. An exit requested by a callback dispatched for a NON-owner thread (one holding
`mcrfpy.lock()` that called `automation.*`) is not raised in that thread (`propagatePendingExit`
only raises on the clock owner): it stays pending and the owner exits the process when its
frame unwinds. A binding entered with an exit already pending raises it first, before doing
anything; every `automation.*` event injector and the `Scene` constructor are such bindings.
Under `-i` a callback's `sys.exit()` is printed and the game continues, as a top-level one does
in this engine. Gate: `tests/regression/issue_557_callback_sys_exit_test.py`.

**Uncaught callback exceptions fail the run (#569).** The same machinery carries every
callback exception, not only `SystemExit`. `print_callback_error(what)` /
`print_callback_exception()` decide in one place (`McRFPy_API::deferCallbackError`):
- **inside a frame, `config.exit_on_exception` set** (the default; read when the exception
  happens): the exception is recorded, NOT printed, with its traceback and a PEP 678 note
  (`raised in a Timer callback run by the engine`); the frame stops at the `exitPending()`
  checkpoints; `step()`/`advance()` and the synchronous dispatchers re-raise the ORIGINAL
  exception into the caller's Python code, which may catch it (then nothing else happens: a
  caught exception does not change the exit status). Windowed, `exitForPendingSystemExit()`
  prints it once, stops the loop and `run()` ends in `_Exit(exit_code)` (1) after flushing
  `sys.stdout`/`sys.stderr` and stdio (#144's reason for `_Exit` stands; it used to be
  `_Exit(0)` unconditionally). Under `-i` it is printed and the loop carries on. A background
  clock owner (#411) gets it from its own `step()`; one raised for a non-owner stays pending
  for the owner, as for `SystemExit`.
- **outside a frame** (a callback fired by the script's own top-level `activate()`, an
  automation call, a render outside a frame): printed with its `"<what> callback raised an
  exception:"` header, and `signalCallbackException()` latches exit status 1 (not under `-i`):
  the windowed loop stops at its next frame end, `main()` returns 1. A script that then calls
  `sys.exit(0)` itself still exits 0 (nothing raised into it).
- **continue mode** (`--continue-after-exceptions`, `exit_on_exception = False`): printed with
  the header every time; nothing raised, no latch.
Call sites only call `print_callback_error()`/`print_callback_exception()`: never follow them
with `PyErr_Clear()` or `signalPythonException()` (a latch set for an exception the script
caught would fail the run anyway). The developer console is a REPL, not a callback
(`mcrf::PyExec`, `src/devtools/PyExec.h`: compile once, run once; tracebacks formatted into
the console): `print_console_exception()` defers only `SystemExit`, and the console never ends
the run (#730): while PyExec runs on the calling thread (`PyExec::runningOnThisThread()`),
`deferCallbackError` keeps a non-exit callback exception for the console whatever
`exit_on_exception` says (a re-raising dispatcher hands it to the line; the rest are reported
when the run returns, `takeConsoleCallbackError()`), and `signalCallbackException` latches
nothing. Callbacks that fire later from the frame loop follow the policy above. Gates:
`tests/regression/issue_569_callback_exception_exit_test.py`,
`tests/regression/issue_730_console_callback_exception_test.py`.

**A script that raises at top level fails the run (#581)**, through the same policy
(`signalCallbackException`: not under `-i`, not with `--continue-after-exceptions`): an
`--exec` script that raised (a `SyntaxError` included) prints `mcrogueface: --exec script
failed: <path>`, no later `--exec` script and no frame runs, and the run exits 1; a main
script or `scripts/game.py` that raised ends the run before its first frame. With
`--continue-after-exceptions` the error is printed and later scripts run. A script that
catches the failure and calls `sys.exit(0)` still exits 0. Gate:
`tests/regression/issue_581_exec_failure_exit_test.py`.

**Frames do not nest (#551).** `step()`/`advance()` from inside any callback raise
`RuntimeError`, windowed as well (it used to return 0.0 there): `GameEngine::inFrame()`,
checked once in `frameAdvanceAllowed`.

**Shutdown closes the frame lock (#556).** CPython joins non-daemon threads before the
`atexit` handlers run, so the lock is closed by a hook registered with
`threading._register_atexit` (runs before the join). Those hooks run in REVERSE order and a
`ThreadPoolExecutor` (so `asyncio.to_thread`) registers one that joins its workers, so a thread
about to wait in `lock()` first moves our entry to the end of `threading._threading_atexits`
(`McRFPy_API::keepShutdownHookFirst`; the private name is checked at import and pinned by
`tests/regression/issue_556_*`). Waiters and later `mcrfpy.lock()` calls
in threads that would have to wait raise `RuntimeError("engine is shutting down")`, and the
lock is never granted after that. It closes only when no thread can open a window any more:
now if the exiting main thread owns the clock or nobody does, otherwise when the thread that
drives the clock ends (`GameEngine::closeFrameLockForShutdown`; the owner's thread-exit is
its only release point) -- but at once if that owner is a daemon thread, which never ends before
the interpreter is torn down (recorded at `claimClock()`). The clock owner's own `lock()` stays a no-op after shutdown
(`atexit` handlers and `__del__` on the main thread may take it). A driver that stops
stepping but stays alive while a non-daemon thread waits in `lock()` still hangs the exit.

**Engine overlay (#730).** `mcrf::EngineOverlay` (`src/EngineOverlay.h`) is an engine-owned
root, one per window, owned by the window's `EngineWindow` beside its `WindowInput`
(`mainWindow().overlay`, `overlay(id)`): a transparent window-sized `UIFrame` whose children are the
content (the developer tools are its first occupant). Content joins and leaves only through
`add()`/`remove()`. **Draw slot:** `doFrame()` only, a second pass on the backbuffer after the
scene and the profiler, in window pixels (`EngineOverlay::view()`, not the game view), and not at
all while empty; never `renderScene()`, so no screenshot and no `get_metrics()` count shows it
(the `window_image` test hook draws it as a second pass over a capture). **Routing:**
pointer input runs over the window's ordered roots `[overlay, current scene]`
(`GameEngine::routeButton`/`routeScroll`/`routeHover`, `inputStack()`): the capture's holder
first, whichever root it is under (`mcrf::rootOf`); else the overlay if its hit path is
non-empty (unconsumed, the event stops there, as at any root); else the scene
(`PyScene::routeButton`/`routeScroll`). Each root sees its own space (`InputRoot::space`;
`InputEvent::pixel` is the window-pixel position). A scene switch ends only the scene's hover
and capture. Hover is hit-tested on motion, so content that appears, disappears or moves under
a still pointer marks it (`add()`/`remove()` do; other changes call `markHoverDirty()`) and
the next frame re-runs the diff at the last pointer position (`refreshOverlayHover`). The
overlay has its own keyboard focus (never `scene.focused`): a press on its content focuses it,
any other press clears it; while focused, keys and text go to its chain first and only a
truthy return consumes. A key keeps the owner its PRESSED found until the RELEASED: one the
overlay consumed is its own (`WindowInput::overlay_keys`; Unknown keys, which cannot be told
apart, share `unknown_key_owner`), never held for the game, and gets its RELEASED even if
a dev-tool hotkey also took it. A keystroke's text goes only where its key could still have
gone: a key the overlay consumed types into the overlay only; a key `scene.on_key` consumed
types into `scene.on_text` only (not the overlay, not the focus chain). **Rules for overlay content:**
never create a `Timer` or an `Animation` for it (the cookbook launcher sweeps both; tick from
`doFrame` as `TerminalLayer::tickAll` does); never give an overlay drawable a Python wrapper
(`to_python`, a converter; `mcrfpy.mouse.capture` is None for an overlay holder); release
anything Python it ever holds in `EngineOverlay::release()` (called by
`releasePythonReferences()`, #468). There is no Python access to it: `tests/integration/devtools_overlay_absence_test.py`
holds it absent from children/find/screenshots/hit-testing and `devtools_launcher_test.py` has
it survive the launcher.

**Developer tools (#730).** `mcrf::DevTools` (`src/devtools/DevTools.h`, the window's `EngineWindow::devtools`,
`devTools(id)`) owns the console (`ConsolePanel`), the code editor (`EditorPanel`) and the scene
explorer (`ExplorerPanel`, over `SceneTreeModel`): `UIPanel` subclasses built from the engine
widgets, on the engine overlay, built lazily on first open, hidden by removal from the overlay.
User guide: `docs/devtools.md`. Enabled is tri-state (`GameEngine::devToolsEnabled()`): never
set, on with a window (desktop and web), off under `--headless`; `set_dev_console()` sets it.
Hotkeys go through `filterDevInput` (D4: hidden -> open and focused, open unfocused -> focused,
focused -> hidden). While a tool holds the overlay's focus (`devToolsOwnKeyboard()`, #613's
"owns the keyboard"), `routeOverlayKey` hands it EVERY key event, game-pressed keys' repeats and
releases included, and each panel consumes every key and text event it is given (D3); Esc or a
press outside the tools releases it. Python typed at the console or run from the editor goes
through `mcrf::PyExec` in `__main__`; output comes back through a `ConsoleChannel` (other
threads' writes are drained on the `WidgetClock`). The explorer's activation of a drawable row
binds it as `_x` in `__main__` (the one place a tool makes a wrapper, on request). Test hooks:
`console_state()`, `console_fault()`, `window_image()`.

`tools/lint_bindings.py` (tree-sitter, `make lint-bindings`) enforces all of this:
identity-type construction outside a converter (via `tp_alloc`, `Foo::pynew`, or
`PyObject_New`), direct `PythonObjectCache::` use, a new reference passed inline to a
non-stealing call, an unreleased `from_arg()`, the pin touched outside its owner, a
`tp_traverse`/`tp_clear` reaching into the C++ object without `owns_exclusively`, a parent
link without `canAdopt` (`adopt-unchecked`), an entity-list insert without
`removeFromGrid`/`removeFromViewport` (`entity-unlinked`), a value or input-enum type spelled
`sf::` anywhere in `src/` (`backend-type`, #754: use the `mcrf::` name; `BACKEND_TYPES` is the
list; never baselined), and the backend outside its directory (`backend-leak`, #755, #731): an
SDL header (`<SDL3/...>`, `<SDL3_mixer/...>`) outside `src/backend/sdl3/`, a `backend/` header
outside `src/backend/` or another backend's inside one, and SFML anywhere in `src/` (an `sf::`
name, `namespace sf`, `#include <SFML/...>`), which is never baselined. Every
constructed type must be classified identity/value in its `TYPE_CLASS` table. The baseline
(`tools/lint_bindings_baseline.txt`) is empty and may only shrink; `backend-leak` has its own,
`tools/lint_backend_baseline.txt`, empty and shrink-only. A backend finding
in `src/Common.h` or `src/EngineTypes.h` (`HARD_FILES`) can never be baselined: it always fails,
and `--update-baseline` refuses it even with `--allow-growth`. The pre-commit
hook and CI fail on any finding either baseline does not cover. `tools/refactor_check.py FILE --site KEY` is the fast per-file
check (syntax-only compile + lint) used for migrations.

#### Collection Patterns
- `UICollection` wraps `std::vector<std::shared_ptr<UIDrawable>>`
- `UIEntityCollection` wraps `std::vector<std::shared_ptr<UIEntity>>` (#329: was a
  `std::list`; indexing is O(1) now, so don't reintroduce `std::advance`)

### Working Directory Structure
```
build/
├── mcrogueface          # The executable
├── scripts/            
│   └── game.py         # Auto-loaded Python script
├── assets/             # Copied from source during build
└── lib/                # Python libraries (copied from __lib/)
```

### Quick Iteration Tips
- Keep a test script ready for quick experiments
- Use `timeout` to auto-kill hanging processes
- The game expects a window manager; use Xvfb for headless testing
- Python errors go to stderr, game output to stdout
- Segfaults usually mean Python type initialization issues

## Important Notes

- The project uses SDL3 and SDL_mixer 3 for the window, input, GL context and audio (desktop and web), its own renderer (`src/render/`) on OpenGL 3.3 core / ES 3.0, and libtcod for roguelike utilities
- Python scripts are loaded at runtime from the `scripts/` directory
- Asset loading expects specific paths relative to the executable
- Crypt of Sokoban (7DRL 2024), the engine's default game until 0.6.0, is its own game repository now (#703)
- Iterator implementations require careful handling of C++/Python boundaries

## Testing Guidelines

### Test-Driven Development
- **Always write tests first**: Create tests in `./tests/` for all bugs and new features
- **Practice TDD**: Write tests that fail to demonstrate the issue, then pass after the fix
- **Read existing tests**: Check `tests/unit/` and `tests/demo/screens/` for API examples before writing code
- **Close the loop**: Reproduce issue → change code → recompile → run test → verify

### Two Types of Tests

#### 1. Direct Execution Tests (No Game Loop)
For tests that only need class initialization or direct code execution:
```python
# tests/unit/my_feature_test.py
import mcrfpy
import sys

# Test code - runs immediately
frame = mcrfpy.Frame(pos=(0,0), size=(100,100))
assert frame.x == 0
assert frame.w == 100

print("PASS")
sys.exit(0)
```

#### 2. Game Loop Tests (Timer-Based)
For tests requiring rendering, screenshots, or elapsed time:
```python
# tests/unit/my_visual_test.py
import mcrfpy
from mcrfpy import automation
import sys

def run_test(runtime):
    """Timer callback - runs after game loop starts"""
    automation.screenshot("test_result.png")
    # Validate results...
    print("PASS")
    sys.exit(0)

test_scene = mcrfpy.Scene("test")
ui = test_scene.children
ui.append(mcrfpy.Frame(pos=(50,50), size=(100,100)))
mcrfpy.current_scene = test_scene
timer = mcrfpy.Timer("test", run_test, 100)
```

### Key Testing Principles
- **Screenshots draw, then capture (#568)**: `automation.screenshot()` / `Window.screenshot()`
  render the current state into an offscreen target and save it, synchronously, wherever they
  are called: inside a Timer callback or outside, headless or windowed, on the main thread or
  in a thread holding `mcrfpy.lock()` (the main thread draws it, #755). A shot inside a callback
  includes that callback's changes so far; no `step()` or timer is needed before a shot. Each
  shot costs one render (none otherwise; `step()` never draws). The window, the profiler overlay
  and the developer tools (the engine overlay) are not part of it. A shot from a warnings hook during a draw raises.
  A transparent window's shot is straight alpha (the frame's alpha, colour unpremultiplied, #732 S2).
  A `Viewport3D`'s 3D content is part of the shot, headless and windowed (#585, #606). A shot
  is a pure render: Entity3D walks and skeletal animation advance on the simulation clock with
  timers and animations (`Viewport3D::updateAll`, every frame and every `step()`, drawn or
  not, #634), never in a draw.
- **`--screenshot [path]` (#584)**: once the startup script(s) (`--exec` scripts, a main
  script, or `scripts/game.py`) have set the scene up, draw it as `automation.screenshot()`
  does, save it to `path` (default `screenshot.png`) and exit: 0 if written, 1 if not. No frame
  runs, headless or windowed. A script that raised fails the run first (#581); a script's own
  `sys.exit()` ends the run before the shot.
- **Never assert elapsed time (#833)**: a test's verdict comes from behaviour, and the runner has no
  per-test time budget, only a hang detector that does not count time spent waiting for a CPU. No
  `timeout=` on child processes, no sleep before an assertion: `tests/README.md`, "Time".
- **Use automation API**: `automation.screenshot()`, `automation.click()` for visual testing
- **Exit properly**: Always call `sys.exit(0)` for PASS or `sys.exit(1)` for FAIL
- **Headless mode**: Use `--headless --exec` for CI/automated testing
- **`MCRF_GL=es`** runs the desktop build on an OpenGL ES 3.0 context, the web's GL: use it to
  reproduce a web-only render or shader failure natively.
- **Script directory on `sys.path` (#452, #709)**: a main script's directory replaces `E/scripts`
  at `sys.path[0]`; each `--exec` script's directory is inserted in front before it runs (earlier
  ones and `E/scripts` stay), so a test imports its sibling helpers with no `sys.path` edits. One
  choke point: `McRFPy_API::setScriptDir()`. `-c`/`-m` add nothing. Order: `docs/sys-path-order.md`.
- **Check examples first**: Read `tests/demo/screens/*.py` for correct API usage

### API Quick Reference (from tests)
```python
# Scene: create and activate a scene, or create another scene
mcrfpy.current_scene = mcrfpy.Scene("test")
demo_scene = mcrfpy.Scene("demo")
mcrfpy.window.scene = demo_scene  # the same thing: current_scene is mcrfpy.window.scene
# mcrfpy.Window() raises RuntimeError: one window (a second is #732)

# Animation: construct via the object's .animate() method (mcrfpy.Animation no longer exported).
frame.animate("x", 500.0, 2.0, mcrfpy.Easing.EASE_IN_OUT)

# Animation callbacks (#229) receive (target, property, final_value):
def on_anim_complete(target, prop, value):
    print(f"{type(target).__name__}.{prop} reached {value}")
frame.animate("x", 500.0, 2.0, mcrfpy.Easing.EASE_IN_OUT, callback=on_anim_complete)

# Caption: use keyword arguments to avoid positional conflicts
cap = mcrfpy.Caption(text="Hello", pos=(100, 100))

# Grid center: uses pixel coordinates, not cell coordinates
grid = mcrfpy.Grid(grid_size=(15, 10), pos=(50, 50), size=(400, 300))
grid.center = (120, 80)  # pixels: (cells * cell_size / 2)
# grid center defaults to the position that puts (0, 0) in the top left corner of the grid's visible area.
# set grid.center to focus on that position. To position the camera in tile coordinates, use grid.center_camera():
grid.center_camera((14.5, 8.5)) # offset of 0.5 tiles to point at the middle of the tile

# Grid texture / cell size (#453, #454): a grid made without texture= has none and 1x1 cells
# until a view first DRAWS it (screenshot or windowed frame; step() never draws), which then
# assigns mcrfpy.default_texture with a mcrfpy.TextureWarning. Tests doing 16px pixel math or
# clicks before drawing must pass texture=mcrfpy.default_texture (or set grid.cell_size).
# Layers/entities without their own texture have .texture None and draw with grid.texture.

# Grid.step (turn manager): advances all entities by n turns in turn_order order.
grid.step(n=1, turn_order=None)  # turn_order=None = use each entity's .turn_order (ascending)

# Entity behaviors (set_behavior + Behavior enum):
enemy.set_behavior(mcrfpy.Behavior.SEEK, pathfinder=dijkstra_map)
enemy.set_behavior(mcrfpy.Behavior.WAYPOINT, waypoints=[(5, 5), (10, 10)], turns=3)
enemy.labels = {"hostile", "medium"}  # frozenset of str, for collision/targeting
enemy.turn_order = 2                  # higher = later in turn; 0 = skip
enemy.cell_pos                        # logical cell (Vector), distinct from draw_pos

# Trigger callback (fires on DONE, BLOCKED, ARRIVED, etc.):
def on_trigger(trigger, data):
    if trigger == mcrfpy.Trigger.DONE: ...
enemy.step = on_trigger

# Input (#730, guide docs/input.md, gated by tests/integration/input_guide_recipes_test.py).
# THE RETURN RULE: a truthy return consumes; None/False passes the event on. It holds for
# on_click, on_cell_click, on_scroll, on_key, on_text (drawables and scenes). A raise counts as
# consumed. Hover and focus callbacks cannot consume (their return is not read). Beware
# `lambda ...: cond and f()`: its value decides. Every callback is a property or a subclass method.

# Keyboard handler (#184): receives Key and InputState enums. A held key arrives as one
# PRESSED, then REPEATED for each auto-repeat (#549), then RELEASED: hotkeys test PRESSED,
# held-key movement accepts PRESSED and REPEATED.
def on_key(key, action):
    if key == mcrfpy.Key.NUM_1 and action == mcrfpy.InputState.PRESSED:
        demo_scene.activate()
        return True              # consumed: a focused drawable does not see it
scene.on_key = on_key
# Keys and text go to scene.on_key / scene.on_text FIRST; unconsumed, to scene.focused's on_key /
# on_text, then its ancestors' (text of a key the scene consumed skips the focus chain). Focus:
# a press focuses the deepest drawable under it with on_click AND on_key/on_text, any other press
# clears it; drawable.focus()/unfocus(), scene.focused (Drawable | None), on_focus()/on_unfocus().
# Each scene remembers its focus across switches. No Tab traversal.

# Mouse callbacks (#230):
# on_click receives (pos: Vector, button: MouseButton, action: InputState); pos in game coords
def on_click(pos, button, action):
    if button == mcrfpy.MouseButton.LEFT and action == mcrfpy.InputState.PRESSED:
        print(f"Clicked at {pos.x}, {pos.y}")
        return True              # consumed: ancestors don't see it, and the press captures
frame.on_click = on_click
# Hit-test: the topmost drawable (as drawn: shape, rotation, clipping, z_index, visible,
# scene.pos/visible) that HAS a click handler, then bubble to each ancestor until truthy.
# Opacity is per kind (click / hover / scroll): a drawable without a handler of that kind is
# transparent to it. No click-through property: no handler = through, `return True` = block.
# Mouse capture (#590): a press a handler CONSUMES captures the mouse for that drawable; an
# unconsumed press captures nothing. Until every button it took is released, it alone gets every
# press/release (on_click, no bubbling) and every motion (on_move) wherever they happen;
# mcrfpy.mouse.capture is that drawable or None. A scene switch releases it (the holder gets the
# release). A release the window never got is delivered on the next press of that button, or
# on focus loss. A handler that acts on RELEASED and cares where it happened tests the position.

# Wheel: on_scroll(pos: Vector, delta: Vector), delta in notches (floats), +y up, +x right, one
# axis per event; topmost drawable with on_scroll, then bubble. Never captured, never on_click.
# MouseButton.SCROLL_* are gone. automation.scroll(+n, horizontal=True) turns RIGHT.
# TerminalLayer: term.scroll(pos_cells, delta, mods=None) is the wheel; history is
# term.scroll_history(rows).

# Hover callbacks (#230) receive only position, and cannot be consumed:
def on_enter(pos):
    print(f"Entered at {pos.x}, {pos.y}")
frame.on_enter = on_enter  # Also: on_exit, on_move
# Hovered = the topmost drawable with a hover handler, plus its ancestors (enter outermost
# first, exit deepest first). Hidden/removed -> on_exit at the next pointer event; a scene
# switch fires the old scene's exits.

# Grid cell callbacks (#230):
# on_cell_click receives (cell_pos: Vector, button: MouseButton, action: InputState). It runs
# FIRST; the view's on_click runs only if it returned falsy. The wheel never reaches it.
# on_cell_enter/on_cell_exit receive only (cell_pos: Vector); hovered_cell is already updated.

# Origin (#692): parent = pos + R(rotation)·S·(local - origin), S = a Sprite's scale (else 1).
# origin is the anchor (0.6's convention): pos places it, rotation and scale turn and grow
# about it. In local unscaled units (Sprite: texture pixels); (0, 0): pos is the top-left.
# A drawable's placement applies to its children (#812): a turned Frame turns them, a Grid's
# zoom scales them. To keep one upright, make it a sibling placed with container.to_global(p).
```

## Development Best Practices

### Testing and Deployment
- **Keep tests in ./tests, not ./build/tests** - ./build gets shipped, tests shouldn't be included
- **Run full suite before commits**: `cd tests && python3 run_tests.py`

## Documentation Guidelines

The 3D system (`Viewport3D` and friends) has a user guide, `docs/3D_SYSTEM_GUIDE.md`, built on
snippets 520-533 plus `tests/integration/guide_3d_testing_example_test.py`; every fence is checked
against its source by `tests/integration/guide_3d_sync_test.py` and its claims by
`guide_3d_recipes_test.py`. Change a snippet and the guide together.

The terminal system (`TerminalLayer`, `Texture.from_font`) has a user guide, `docs/terminal.md`,
built on snippets 510-515; its callbacks and the PTY recipe are gated by
`tests/integration/terminal_guide_recipes_test.py` and `terminal_pty_test.py`.

The input system (clicks, capture, hover, the wheel, keys, focus, origins) has a user guide,
`docs/input.md` (#730). Every ```python fence in it sits under a `<!-- recipe: NAME -->` marker
and `tests/integration/input_guide_recipes_test.py` runs it and drives it with `automation`
(a fence with no marker or no driver fails); the focused-Grid wiring in `docs/terminal.md` is a
recipe there too. The input properties' docstrings are written once, in `src/InputDocs.h`.

Grid cell sizes, sprite stretching and the clean-pixel factor chain (sprite size, cell size,
`zoom`, window scale) are `docs/grid-cell-sizes.md` (#455), under the same recipe-marker rule, run
by `tests/integration/grid_cell_sizes_guide_recipes_test.py`; its pixel claims are
`tests/unit/grid_cell_sizes_test.py` and, for the window scale, `grid_cell_sizes_window_scale_test.py`.

The widgets (`Theme`, `Button`, `TextInput`, `TextArea`, `Panel`, `ScrollView`, `TreeView`,
`TreeNode`, #730; C++ in `src/widgets/`, `src/Theme.h`) have a user guide, `docs/widgets.md`,
under the same recipe-marker rule, run by `tests/integration/widgets_guide_recipes_test.py`.
Their classes are in `STRICT_CLASSES` (`tests/unit/test_stubs.py`): type every new member's
docstring. Text widgets and trees are a `TerminalLayer` in a private `GridView` (never handed to
Python), so they build a font atlas and need a display; `mcrfpy.theme` is read live (restyle by
`Theme::generation`); a widget's C++ hooks (`press_hook`, `select_hook`, ...) run only when the
Python callback is unset, and the native explorer model never creates a wrapper for display.

### Documentation Macro System

**As of 2025-10-30, McRogueFace uses a macro-based documentation system** (`src/McRFPy_Doc.h`) that ensures consistent, complete docstrings across all Python bindings.

#### Include the Header

```cpp
#include "McRFPy_Doc.h"
```

#### Documenting Methods

For methods in PyMethodDef arrays, use `MCRF_METHOD`:

```cpp
{"method_name", (PyCFunction)Class::method, METH_VARARGS,
 MCRF_METHOD(ClassName, method_name,
     MCRF_SIG("(arg1: type, arg2: type)", "return_type"),
     MCRF_DESC("Brief description of what the method does."),
     MCRF_ARGS_START
     MCRF_ARG("arg1", "Description of first argument")
     MCRF_ARG("arg2", "Description of second argument")
     MCRF_RETURNS("Description of return value")
     MCRF_RAISES("ValueError", "Condition that raises this exception")
     MCRF_NOTE("Important notes or caveats")
     MCRF_LINK("docs/guide.md", "Related Documentation")
 )},
```

#### Documenting Properties

For properties in PyGetSetDef arrays, use `MCRF_PROPERTY`:

```cpp
{"property_name", (getter)getter_func, (setter)setter_func,
 MCRF_PROPERTY(property_name,
     "Brief description of the property. "
     "Additional details about valid values, side effects, etc."
 ), NULL},
```

#### Available Macros

- `MCRF_SIG(params, ret)` - Method signature
- `MCRF_DESC(text)` - Description paragraph
- `MCRF_ARGS_START` - Begin arguments section
- `MCRF_ARG(name, desc)` - Individual argument
- `MCRF_RETURNS(text)` - Return value description
- `MCRF_RAISES(exception, condition)` - Exception documentation
- `MCRF_NOTE(text)` - Important notes
- `MCRF_LINK(path, text)` - Reference to external documentation

#### Documentation Prose Guidelines

**Keep C++ docstrings concise** (1-2 sentences per section). For complex topics, use `MCRF_LINK` to reference external guides:

```cpp
MCRF_LINK("docs/animation-guide.md", "Animation System Tutorial")
```

**External documentation** (in `docs/`) can be verbose with examples, tutorials, and design rationale.

### Regenerating Documentation

After modifying C++ inline documentation with MCRF_* macros:

1. **Rebuild the project**: `make -j$(nproc)`

2. **Generate all documentation** (recommended - single command):
   ```bash
   ./tools/generate_all_docs.sh
   ```
   This creates:
   - `docs/api_reference_dynamic.html` - HTML API reference
   - `docs/API_REFERENCE_DYNAMIC.md` - Markdown API reference
   - `docs/mcrfpy.3` - Unix man page (section 3)
   - `stubs/mcrfpy.pyi` - Type stubs for IDE support

3. **Or generate individually**:
   ```bash
   # API docs (HTML + Markdown)
   ./build/mcrogueface --headless --exec tools/generate_dynamic_docs.py

   # Type stubs: generated by introspection, @overload from "a or b" doc signatures
   ./build/mcrogueface --headless --exec tools/generate_stubs_v2.py

   # Man page (requires pandoc)
   ./tools/generate_man_page.sh
   ```

**System Requirements:**
- `pandoc` must be installed for man page generation: `sudo apt-get install pandoc`

### Important Notes

- **Single source of truth**: Documentation lives in C++ source files via MCRF_* macros
- **McRogueFace as Python interpreter**: Documentation scripts MUST be run using McRogueFace itself, not system Python
- **Use --headless --exec**: For non-interactive documentation generation
- **Link transformation**: `MCRF_LINK` references are transformed to appropriate format (HTML, Markdown, etc.)
- **No manual dictionaries**: The old hardcoded documentation system has been removed

### Documentation Pipeline Architecture

1. **C++ Source** → MCRF_* macros in PyMethodDef/PyGetSetDef arrays
2. **Compilation** → Macros expand to complete docstrings embedded in module
3. **Introspection** → Scripts use `dir()`, `getattr()`, `__doc__` to extract
4. **Generation** → HTML/Markdown/Stub files created with transformed links
5. **No drift**: Impossible for docs and code to disagree - they're the same file!

The macro system ensures complete, consistent documentation across all Python bindings.

### Adding Documentation for New Python Types

When adding a new Python class/type to the engine, follow these steps to ensure it's properly documented:

#### 1. Class Docstring (tp_doc)

In the `PyTypeObject` definition (usually in the header file), set `tp_doc` with a comprehensive docstring:

```cpp
// In PyMyClass.h
.tp_doc = PyDoc_STR(
    "MyClass(arg1: type, arg2: type)\n\n"
    "Brief description of what this class does.\n\n"
    "Args:\n"
    "    arg1: Description of first argument.\n"
    "    arg2: Description of second argument.\n\n"
    "Properties:\n"
    "    prop1 (type, read-only): Description of property.\n"
    "    prop2 (type): Description of writable property.\n\n"
    "Example:\n"
    "    obj = mcrfpy.MyClass('example', 42)\n"
    "    print(obj.prop1)\n"
),
```

#### 2. Method Documentation (PyMethodDef)

For each method in the `methods[]` array, use the MCRF_* macros:

```cpp
// In PyMyClass.cpp
PyMethodDef PyMyClass::methods[] = {
    {"do_something", (PyCFunction)do_something, METH_VARARGS,
     MCRF_METHOD(MyClass, do_something,
         MCRF_SIG("(value: int)", "bool"),
         MCRF_DESC("Does something with the value."),
         MCRF_ARGS_START
         MCRF_ARG("value", "The value to process")
         MCRF_RETURNS("True if successful, False otherwise")
     )},
    {NULL}  // Sentinel
};
```

#### 3. Property Documentation (PyGetSetDef)

For each property in the `getsetters[]` array, include a docstring:

```cpp
// In PyMyClass.cpp
PyGetSetDef PyMyClass::getsetters[] = {
    {"property_name", (getter)get_property, (setter)set_property,
     "Property description. Include (type, read-only) if not writable.",
     NULL},
    {NULL}  // Sentinel
};
```

**Important for read-only properties:** Include "read-only" in the docstring so the doc generator detects it:
```cpp
{"name", (getter)get_name, NULL,  // NULL setter = read-only
 "Object name (str, read-only). Unique identifier.",
 NULL},
```

#### 4. Register Type in Module

Ensure the type is properly registered in `McRFPy_API.cpp` and its methods/getsetters are assigned:

```cpp
// Set methods and getsetters before PyType_Ready
mcrfpydef::PyMyClassType.tp_methods = PyMyClass::methods;
mcrfpydef::PyMyClassType.tp_getset = PyMyClass::getsetters;

// Then call PyType_Ready and add to module
```

#### 5. Regenerate Documentation

After adding the new type, regenerate all docs:

```bash
make -j4  # Rebuild with new documentation
cd build
./mcrogueface --headless --exec ../tools/generate_dynamic_docs.py
cp docs/API_REFERENCE_DYNAMIC.md ../docs/
cp docs/api_reference_dynamic.html ../docs/
```

#### 6. Type Stubs (generated; never edit by hand)

`stubs/mcrfpy.pyi` is generated (gitignored) by `tools/generate_stubs_v2.py` from the live
module, so a new type appears in it once it is exported. There is no hand-maintained stub:
a `stubs/mcrfpy/` package would shadow the generated file for type checkers (it did, #611,
and hid every 3D class); `tests/unit/test_stubs.py` fails if one exists. The generator
fails (exit 1) when a public name or a type the API returns (an "internal" type such as
`VoxelPoint`, found via `type.__subclasses__`) is not declared. Types come from the
docstrings, so write them so the generator can read them:

- the class doc's first line is the constructor: `MyClass(arg1: int, arg2: str = 'x')`;
- a method's `MCRF_SIG`/first line uses Python annotations; `a or b` forms become `@overload`;
- a property doc starts with its type: `"Position (tuple[float, float, float]). ..."`;
- a subscriptable type says so in its class doc: `obj[key: Key | int | str] -> bool`.

The generator prints how many members it could not type; `test_stubs.py` requires the 3D
classes and `Keyboard` (`STRICT_CLASSES`) to have none.

### Documentation Extraction Details

The doc generator (`tools/generate_dynamic_docs.py`) uses Python introspection:

- **Classes**: Detected via `inspect.isclass()`, docstring from `cls.__doc__`
- **Methods**: Detected via `callable()` check on class attributes
- **Properties**: Detected via `types.GetSetDescriptorType` (C++ extension) or `property` (Python)
- **Read-only detection**: Checks if "read-only" appears in property docstring

If documentation isn't appearing, verify:
1. The type is exported to the `mcrfpy` module
2. Methods/getsetters arrays are properly assigned before `PyType_Ready()`
3. Docstrings don't contain null bytes or invalid UTF-8

---

- Close issues automatically in gitea by adding to the commit message "closes #X", where X is the issue number. This associates the issue closure with the specific commit, so granular commits are preferred. You should only use the MCP tool to close issues directly when discovering that the issue is already complete; when committing changes, always such "closes" (or the opposite, "reopens") references to related issues. If on a feature branch, the issue will be referenced by the commit, and when merged to master, the issue will be actually closed (or reopened).
