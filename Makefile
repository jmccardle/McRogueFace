# McRogueFace Build Makefile
# Usage:
#   make              - Build for Linux (default)
#   make windows      - Cross-compile for Windows using MinGW (release)
#   make windows-debug - Cross-compile for Windows with console & debug symbols
#   make clean        - Clean Linux build
#   make clean-windows - Clean Windows build
#   make run          - Run the Linux build
#
# Dependencies (fresh clone: `make deps && make`):
#   make deps         - Build SFML, libtcod, CPython from submodules into __lib/, and libghostty-vt
#                       (static; Zig 0.17.1 is downloaded and sha256-checked) into __lib_static/
#   make deps-ft      - Same, plus the free-threaded CPython into __lib_ft/
#   (no root? tools/fetch_dev_headers.sh, then export MCRF_SYSROOT=...)
#
# Embedded CPython (see tools/build_python.sh):
#   make python       - Build modules/cpython and stage it into __lib/
#   make python-ft    - Build the free-threaded (3.Xt) variant into __lib_ft/
#   make python-debug - pydebug (3.Xd) into __lib_debug/  (for debug/asan/fuzz)
#   make python-tsan  - free-threaded pydebug + TSan (3.Xtd) into __lib_tsan/ (for tsan)
#   make python-windows - Fetch python.org's embeddable 3.X into __lib_windows/ (for windows)
#   make deps-windows - CPython + SFML + libtcod + libghostty-vt for MinGW into __lib_windows/ (for windows)
#   make python-wasm  - Cross-build modules/cpython for Emscripten (for wasm; needs emsdk_env.sh)
#   make free-threaded - Build McRogueFace against __lib_ft/ in build-ft/
#
# Null backend (#755): no window, no rasterizer, no audio device; links no SFML/GL/X11:
#   make null         - Build build-null/mcrogueface (-DMCRF_BACKEND=null; --headless only)
#   make null-test    - Build it, then run its test (tests/integration/null_backend_test.py)
#
# SDL3 backend (#731, being built), beside SFML until it replaces it:
#   make sdl3         - Build build-sdl3/mcrogueface (-DMCRF_BACKEND=sdl3)
#   make sdl3-hooks   - The same with the test hooks, in build-sdl3-hooks/
#   make sdl3-asan    - The same as `make asan` (ASan + UBSan, hooks), in build-sdl3-asan/
#   make sdl3-asan-test / sdl3-tsan-test - asan-test / tsan-test on build-sdl3-asan / build-sdl3-tsan
#   make sdl3-shots   - Snippet shots on build-sdl3 on a GL 3.3 core and a GLES 3.0 context:
#                       the two must be byte-identical (#731 Q13); SHOT_BASE=<dir> also diffs core
#   make sdl3-test    - The suite on build-sdl3 (packaging too), then sdl3-shots (SHOT_BASE= too)
#   make sdl3-hooks-test - The suite on build-sdl3-hooks (the _mcrf_testhooks tests run)
#   make windows-sdl3 - The same for Windows (MinGW) in build-windows-sdl3/
#   make wasm-sdl3    - The same for the web (full game + REPL shell) in build-emscripten-sdl3/
#   make package-linux-sdl3   - dist/sdl3/McRogueFace-<v>-Linux.tar.gz, from build-sdl3/
#   make package-windows-sdl3 - dist/sdl3/McRogueFace-<v>-Windows.zip, from build-windows-sdl3/
#   make package-web-sdl3     - dist/sdl3/McRogueFace-<v>-WASM.zip, from build-wasm-game-sdl3/
#   make playground-sdl3 / wasm-game-sdl3 - the playground / clean game web builds on SDL3
#   make test-wasm-sdl3 - run_wasm_tests.py on both SDL3 web builds, key tests on the playground
#
# Profiling (see docs/profiling.md):
#   make profile      - RelWithDebInfo + frame pointers build in build-profile/
#   make callgrind SCRIPT=tests/benchmarks/foo.py - Callgrind a headless benchmark
#   make gauntlet     - Windowed Gauntlet run under a memory cgroup (GAUNTLET_MEM=4G)
#
# WebAssembly / Emscripten:
#   make wasm         - Build full game for web WITH the REPL console (dev/debug build)
#   make wasm-game    - Build the clean full game for web (fullscreen, no REPL) -- shipped
#   make playground   - Build minimal playground for web REPL
#   make serve        - Serve the clean game (build-wasm-game) locally on port 8080
#   make serve-game   - Serve the clean game (build-wasm-game) locally on port 8080
#   make serve-dev    - Serve the wasm dev build with REPL console (build-emscripten)
#   make deploy-playground - Copy build-playground/ into SITE_DIR/playground/ for the site
#   make clean-wasm   - Clean Emscripten builds
#
# Packaging:
#   make package-windows        - dist/McRogueFace-<v>-Windows.zip
#   make package-linux          - dist/McRogueFace-<v>-Linux.tar.gz
#   make package-all            - both (one package per platform, #435)
#
# Release:
#   make release VERSION=x.y.z [NEXT_VERSION=x.y.z-dev]
#     Bump, test, docs, smoke-tested packages, commit, tag, site, bump to next -dev
#     (tools/release.sh, #475). Never pushes or publishes.

.PHONY: all linux windows windows-debug clean clean-windows clean-dist run
.PHONY: deps deps-ft python python-ft python-debug python-tsan python-windows deps-windows python-wasm free-threaded
.PHONY: wasm wasm-game wasm-debug playground playground-debug serve serve-game serve-dev serve-playground deploy-playground clean-wasm
.PHONY: package-windows package-linux package-all package-web
.PHONY: release
.PHONY: debug debug-test asan asan-test tsan tsan-test valgrind-test massif-test analyze clean-debug hooks hooks-test
.PHONY: null null-test
.PHONY: sdl3 sdl3-hooks sdl3-asan sdl3-asan-test sdl3-tsan sdl3-tsan-test sdl3-shots sdl3-test sdl3-hooks-test windows-sdl3 wasm-sdl3 playground-sdl3 wasm-game-sdl3 test-wasm-sdl3
.PHONY: package-linux-sdl3 package-windows-sdl3 package-web-sdl3
.PHONY: profile callgrind clean-profile gauntlet
.PHONY: test-wasm-setup test-wasm test-wasm-diff
.PHONY: install-hooks audit-venv lint-bindings

# Number of parallel jobs for compilation
JOBS := $(shell nproc 2>/dev/null || echo 4)

# Test workers for the *-test targets (tests/run_tests.py -j; >1 runs each worker on its own Xvfb)
TEST_JOBS ?= 1

# tsan-test's per-test timeout multiplier. x10 was too little: TSan plus software GL runs the
# rendering tests 12x slower alone (issue_9: 119 s on a 10 s budget), more under -j 8
# (CI run 112: six timeouts, zero race reports).
TSAN_TIMEOUT_MULTIPLIER ?= 30

all: linux

linux:
	@echo "Building McRogueFace for Linux..."
	@mkdir -p build
	@cd build && cmake .. -DCMAKE_BUILD_TYPE=Release && make -j$(JOBS)
	@echo "Build complete! Run with: ./build/mcrogueface"

deps:
	@./tools/build_deps.sh

deps-ft:
	@./tools/build_deps.sh --free-threaded

python:
	@./tools/build_python.sh

python-ft:
	@./tools/build_python.sh --free-threaded

python-debug:
	@./tools/build_python.sh --debug

python-tsan:
	@./tools/build_python.sh --tsan

python-windows:
	@./tools/fetch_windows_python.sh

deps-windows:
	@./tools/build_deps_windows.sh

python-wasm:
	@./tools/build_python_wasm.sh

free-threaded:
	@echo "Building McRogueFace against free-threaded CPython..."
	@mkdir -p build-ft
	@cd build-ft && cmake .. -DCMAKE_BUILD_TYPE=Release -DMCRF_FREE_THREADED_PYTHON=ON && make -j$(JOBS)
	@echo "Build complete! Run with: ./build-ft/mcrogueface"

windows:
	@echo "Cross-compiling McRogueFace for Windows..."
	@mkdir -p build-windows
	@cd build-windows && cmake .. \
		-DCMAKE_TOOLCHAIN_FILE=../cmake/toolchains/mingw-w64-x86_64.cmake \
		-DCMAKE_BUILD_TYPE=Release && make -j$(JOBS)
	@echo "Windows build complete! Output: build-windows/mcrogueface.exe"

windows-debug:
	@echo "Cross-compiling McRogueFace for Windows (debug with console)..."
	@mkdir -p build-windows-debug
	@cd build-windows-debug && cmake .. \
		-DCMAKE_TOOLCHAIN_FILE=../cmake/toolchains/mingw-w64-x86_64.cmake \
		-DCMAKE_BUILD_TYPE=Debug \
		-DMCRF_WINDOWS_CONSOLE=ON && make -j$(JOBS)
	@echo "Windows debug build complete! Output: build-windows-debug/mcrogueface.exe"
	@echo "Run from cmd.exe to see console output"

clean:
	@echo "Cleaning Linux build..."
	@rm -rf build

clean-windows:
	@echo "Cleaning Windows builds..."
	@rm -rf build-windows build-windows-debug

clean-dist:
	@echo "Cleaning distribution packages..."
	@rm -rf dist

clean-all: clean clean-windows clean-wasm clean-debug clean-profile clean-dist
	@echo "All builds and packages cleaned."

run: linux
	@cd build && ./mcrogueface

# Install git hooks by symlinking tools/hooks/* into .git/hooks/ (idempotent).
install-hooks:
	@hooks_dir="$$(git rev-parse --git-path hooks)"; \
	mkdir -p "$$hooks_dir"; \
	for hook in tools/hooks/*; do \
		[ -e "$$hook" ] || continue; \
		name="$$(basename "$$hook")"; \
		ln -sf "$$(pwd)/$$hook" "$$hooks_dir/$$name"; \
		echo "Linked $$hooks_dir/$$name -> $$hook"; \
	done

# Static-analysis venv (tree-sitter-cpp) for the docstring audit and binding lint.
audit-venv: .venv-audit/.requirements-stamp
.venv-audit/.requirements-stamp: tools/requirements-audit.txt
	python3 -m venv .venv-audit
	.venv-audit/bin/pip install -q -r tools/requirements-audit.txt
	@touch $@

# #430: AST lint of hand-rolled CPython recipes, gated against a shrink-only baseline.
lint-bindings: audit-venv
	.venv-audit/bin/python3 tools/lint_bindings_selftest.py
	.venv-audit/bin/python3 tools/lint_bindings.py

# ---------------------------------------------------------------------------
# Documentation / release
#
# Every piece of the docs pipeline already existed; nothing chained them, so the
# site drifted 26 engine commits behind without anything noticing. These targets
# are the chain.
#
# SITE_DIR is the mcrogueface.github.io checkout. Override if yours lives elsewhere:
#     make release-docs SITE_DIR=/path/to/mcrogueface.github.io
# ---------------------------------------------------------------------------
SITE_DIR ?= $(CURDIR)/../mcrogueface.github.io

# Two DIFFERENT refs, easily conflated:
#
#   BASE_REF     the PREVIOUS release. The API delta is measured against it, to answer
#                "what changed, and which pages does that oblige us to revisit?"
#   RELEASE_REF  the tag being CUT. The site pins its source links to it, which is what
#                freezes this version into the site's history.
#
# When cutting a release, set both:
#     make release-docs BASE_REF=0.2.8 RELEASE_REF=0.2.9
#
# Note: BASE_REF must carry api/manifest.json. The manifest infrastructure landed in
# 54624b3, so tags older than that (0.2.8 included) have no baseline to diff against --
# api_delta will say so rather than inventing one.
BASE_REF    ?= $(shell git describe --tags --abbrev=0 2>/dev/null)
RELEASE_REF ?= $(shell git describe --tags --always --abbrev=0 2>/dev/null)

# Regenerate everything derived from the compiled module: man page, API reference
# (HTML + Markdown), type stubs, and the tracked api/manifest.json.
docs: linux
	@./tools/generate_all_docs.sh
	@./build/mcrogueface --headless --exec ../tools/generate_api_manifest.py

# Re-run every docs snippet and stamp its `# mcrf:` header with what actually
# happened (status from the run, verified from the engine, objects from the source).
stamp-snippets: linux
	@python3 tools/stamp_snippets.py

# CI gate: fail if any snippet is broken or its stamp is stale. Writes nothing.
check-snippets: linux
	@python3 tools/stamp_snippets.py --check

# Render a deterministic preview PNG for every snippet into snippet-shots/ (gitignored;
# the images belong in the doc-site repo, which pulls them from here -- see #381). The
# images are a visual-regression oracle: a changed PNG means behaviour changed.
# To compare two builds pixel by pixel (#755): generate_snippet_shots.py --out DIR on each,
# then tools/shot_diff.py BASE_DIR TIP_DIR (the workflow is in that tool's docstring).
snippet-shots: linux
	@python3 tools/generate_snippet_shots.py

# What changed in the API since the last release, and which site pages that
# obligates you to update (resolved via each page's `mcrf.objects` frontmatter).
api-delta:
	@python3 tools/api_delta.py $(BASE_REF) . --site-dir $(SITE_DIR) --format md

# The full release documentation pass. Run this when cutting a tag: it refreshes
# everything the engine derives, proves the published samples still run, rebuilds
# the site's generated reference + snippet library against this engine, and prints
# the checklist of hand-written pages the API change obligates you to revisit.
#
# Deliberately NOT automatic: it does not commit, and it does not touch the
# hand-written pages. It tells you what it found and leaves the judgment to you.
release-docs: docs stamp-snippets snippet-shots
	@echo ""
	@echo "=== Regenerating the site against this engine (SITE_DIR=$(SITE_DIR)) ==="
	@test -d "$(SITE_DIR)" || { echo "SITE_DIR not found: $(SITE_DIR)"; exit 1; }
	@cd "$(SITE_DIR)" && python3 tools/inject_snippets.py --check --engine "$(CURDIR)"
	@cd "$(SITE_DIR)" && python3 tools/build_reference.py
	@cd "$(SITE_DIR)" && python3 tools/build_library.py --ref $(RELEASE_REF)
	@echo ""
	@echo "=== API delta $(BASE_REF) -> now, and the pages it obligates ==="
	@python3 tools/api_delta.py $(BASE_REF) . --site-dir $(SITE_DIR) --format md
	@echo ""
	@echo "Site pinned to RELEASE_REF=$(RELEASE_REF); delta measured from BASE_REF=$(BASE_REF)."
	@echo "Next: review the delta above, update the hand-written pages it names,"
	@echo "      then commit both repos. For a Gitea checklist issue instead, run:"
	@echo "      python3 tools/api_delta.py $(BASE_REF) . --site-dir $(SITE_DIR) --format gitea"

.PHONY: docs stamp-snippets check-snippets snippet-shots api-delta release-docs

# Debug and sanitizer targets
debug:
	@echo "Building McRogueFace with debug Python (pydebug assertions)..."
	@mkdir -p build-debug
	@cd build-debug && cmake .. \
		-DCMAKE_BUILD_TYPE=Debug \
		-DMCRF_TEST_HOOKS=ON \
		-DMCRF_DEBUG_PYTHON=ON && make -j$(JOBS)
	@echo "Debug build complete! Output: build-debug/mcrogueface"

debug-test: debug
	@echo "Running test suite with debug Python..."
	cd tests && MCRF_BUILD_DIR=../build-debug \
		MCRF_LIB_DIR=../__lib_debug \
		MCRF_TIMEOUT_MULTIPLIER=3 \
		python3 run_tests.py -v -j $(TEST_JOBS) --exclude=packaging $(if $(JUNIT_DIR),--junit $(abspath $(JUNIT_DIR))/debug-test.xml)

# Test hooks (#730): the _mcrf_testhooks module, for tests that drive native-only paths (engine
# overlay widgets, the native explorer). debug, asan and tsan have it; this is a Release build
# with it, for iterating on those tests. Never package it (package-engine refuses it). The
# runner runs a test that imports the module only on such a build and reports it as SKIP
# (--no-skip: FAIL) on any other.
hooks:
	@mkdir -p build-hooks
	@cd build-hooks && cmake .. -DCMAKE_BUILD_TYPE=Release -DMCRF_TEST_HOOKS=ON && make -j$(JOBS)
	@echo "Test-hooks build complete! Output: build-hooks/mcrogueface"

hooks-test: hooks
	cd tests && MCRF_BUILD_DIR=../build-hooks python3 run_tests.py -j $(TEST_JOBS) --exclude=packaging

# The null backend (#755 S12): a Release build with no SFML, GL or X11 (src/backend/null/).
# Its test runs from the default suite too (it needs build-null/, an external input there).
null:
	@mkdir -p build-null
	@cd build-null && cmake .. -DCMAKE_BUILD_TYPE=Release -DMCRF_BACKEND=null && make -j$(JOBS)
	@echo "Null-backend build complete! Output: build-null/mcrogueface"

null-test: null
	python3 tests/integration/null_backend_test.py

# The SDL3 backend (#731, plan-731 section 3), one build directory per platform, beside the
# SFML builds until it becomes the default. Needs SDL3 + SDL3_mixer from `make deps`
# (deps-windows, tools/build_deps_wasm.sh for the others).
sdl3:
	@mkdir -p build-sdl3
	@cd build-sdl3 && cmake .. -DCMAKE_BUILD_TYPE=Release -DMCRF_BACKEND=sdl3 && make -j$(JOBS)
	@echo "SDL3-backend build complete! Output: build-sdl3/mcrogueface"

sdl3-hooks:
	@mkdir -p build-sdl3-hooks
	@cd build-sdl3-hooks && cmake .. -DCMAKE_BUILD_TYPE=Release -DMCRF_BACKEND=sdl3 -DMCRF_TEST_HOOKS=ON && make -j$(JOBS)
	@echo "SDL3-backend test-hooks build complete! Output: build-sdl3-hooks/mcrogueface"

sdl3-asan:
	@mkdir -p build-sdl3-asan
	@cd build-sdl3-asan && cmake .. -DCMAKE_BUILD_TYPE=Debug -DMCRF_BACKEND=sdl3 \
		-DMCRF_TEST_HOOKS=ON -DMCRF_DEBUG_PYTHON=ON \
		-DMCRF_SANITIZE_ADDRESS=ON -DMCRF_SANITIZE_UNDEFINED=ON && make -j$(JOBS)
	@echo "SDL3-backend ASan build complete! Output: build-sdl3-asan/mcrogueface"

# The sanitizer suites on the SDL3 backend (#731 plan 11.1): the same environment as asan-test
# and tsan-test, on build-sdl3-asan / build-sdl3-tsan.
sdl3-asan-test: sdl3-asan
	cd tests && MCRF_BUILD_DIR=../build-sdl3-asan \
		MCRF_LIB_DIR=../__lib_debug \
		MCRF_TIMEOUT_MULTIPLIER=5 \
		PYTHONMALLOC=malloc \
		ASAN_OPTIONS="detect_leaks=1:halt_on_error=1:print_summary=1:malloc_context_size=64" \
		LSAN_OPTIONS="suppressions=$(CURDIR)/sanitizers/asan.supp" \
		UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1" \
		python3 run_tests.py -v -j $(TEST_JOBS) --sanitizer=asan --exclude=packaging

sdl3-tsan:
	@mkdir -p build-sdl3-tsan
	@cd build-sdl3-tsan && cmake .. -DCMAKE_BUILD_TYPE=Debug -DMCRF_BACKEND=sdl3 \
		-DMCRF_FREE_THREADED_PYTHON=ON -DMCRF_TEST_HOOKS=ON -DMCRF_DEBUG_PYTHON=ON \
		-DMCRF_SANITIZE_THREAD=ON && make -j$(JOBS)
	@echo "SDL3-backend TSan build complete! Output: build-sdl3-tsan/mcrogueface"

sdl3-tsan-test: sdl3-tsan
	cd tests && MCRF_BUILD_DIR=../build-sdl3-tsan \
		MCRF_LIB_DIR=../__lib_tsan \
		MCRF_TIMEOUT_MULTIPLIER=$(TSAN_TIMEOUT_MULTIPLIER) \
		TSAN_OPTIONS="halt_on_error=1:second_deadlock_stack=1:suppressions=$(CURDIR)/sanitizers/tsan.supp" \
		python3 run_tests.py -v -j $(TEST_JOBS) --sanitizer=tsan --exclude=packaging

# #731 Q13: the device is the GLES 3.0 subset of GL 3.3, so the same shots on an ES context
# must be byte-identical to the core run. SHOT_BASE (a directory of shots, e.g. the SFML
# baseline) is compared with the core run too.
SDL3_SHOTS := build-sdl3/shots
SHOT_JOBS ?= 6
sdl3-shots: sdl3
	@rm -rf $(SDL3_SHOTS) && mkdir -p $(SDL3_SHOTS)
	MCRF_GL=core MCRF_BUILD_DIR=$(CURDIR)/build-sdl3 python3 tools/generate_snippet_shots.py -j $(SHOT_JOBS) --out $(SDL3_SHOTS)/core
	MCRF_GL=es MCRF_BUILD_DIR=$(CURDIR)/build-sdl3 python3 tools/generate_snippet_shots.py -j $(SHOT_JOBS) --out $(SDL3_SHOTS)/es
	python3 tools/shot_diff.py $(SDL3_SHOTS)/core $(SDL3_SHOTS)/es
	@if [ -n "$(SHOT_BASE)" ]; then python3 tools/shot_diff.py $(SHOT_BASE) $(SDL3_SHOTS)/core; fi

# #731 plan 11.1: the suite on build-sdl3, packaging included (tests/packaging/ packages the
# build under test, and build-windows-sdl3 / build-wasm-game-sdl3 when they exist; the Windows
# and web packaging tests SKIP without them),
# then the shots on both GL flavours (sdl3-shots; pass SHOT_BASE=<the SFML baseline> to diff
# against it too). sdl3-hooks-test: the suite on the hooks build, where the _mcrf_testhooks
# tests run instead of SKIP (packaging excluded: package-engine refuses a hooks build).
sdl3-test: sdl3
	cd tests && MCRF_BUILD_DIR=../build-sdl3 MCRF_WINDOWS_BUILD_DIR=../build-windows-sdl3 \
		MCRF_WEB_BUILD_DIR=../build-wasm-game-sdl3 python3 run_tests.py -j $(TEST_JOBS) $(if $(JUNIT_DIR),--junit $(abspath $(JUNIT_DIR))/sdl3-test.xml)
	$(MAKE) sdl3-shots SHOT_BASE=$(SHOT_BASE)

sdl3-hooks-test: sdl3-hooks
	cd tests && MCRF_BUILD_DIR=../build-sdl3-hooks python3 run_tests.py -j $(TEST_JOBS) --exclude=packaging

windows-sdl3:
	@mkdir -p build-windows-sdl3
	@cd build-windows-sdl3 && cmake .. \
		-DCMAKE_TOOLCHAIN_FILE=../cmake/toolchains/mingw-w64-x86_64.cmake \
		-DCMAKE_BUILD_TYPE=Release -DMCRF_BACKEND=sdl3 && make -j$(JOBS)
	@echo "Windows SDL3-backend build complete! Output: build-windows-sdl3/mcrogueface.exe"

wasm-sdl3:
	@if ! command -v emcmake >/dev/null 2>&1; then \
		echo "Error: emcmake not found. Run 'source ~/emsdk/emsdk_env.sh' first."; \
		exit 1; \
	fi
	@mkdir -p build-emscripten-sdl3
	@cd build-emscripten-sdl3 && emcmake cmake .. -DCMAKE_BUILD_TYPE=Release -DMCRF_BACKEND=sdl3
	@emmake make -C build-emscripten-sdl3 -j$(JOBS)
	@echo "WebAssembly SDL3-backend build complete! Files in build-emscripten-sdl3/"

# The playground (REPL shell, playground scripts) and the clean game build (game shell, what the
# release WASM zip ships) on the SDL3 backend (#731 B7), beside the shim's build-playground/ and
# build-wasm-game/ until the default flips (B9) and B10 drops the suffixes.
playground-sdl3:
	@if ! command -v emcmake >/dev/null 2>&1; then \
		echo "Error: emcmake not found. Run 'source ~/emsdk/emsdk_env.sh' first."; \
		exit 1; \
	fi
	@mkdir -p build-playground-sdl3
	@cd build-playground-sdl3 && emcmake cmake .. -DCMAKE_BUILD_TYPE=Release -DMCRF_BACKEND=sdl3 -DMCRF_PLAYGROUND=ON
	@emmake make -C build-playground-sdl3 -j$(JOBS)
	@echo "Playground SDL3-backend build complete! Files in build-playground-sdl3/"

wasm-game-sdl3:
	@if ! command -v emcmake >/dev/null 2>&1; then \
		echo "Error: emcmake not found. Run 'source ~/emsdk/emsdk_env.sh' first."; \
		exit 1; \
	fi
	@mkdir -p build-wasm-game-sdl3
	@cd build-wasm-game-sdl3 && emcmake cmake .. -DCMAKE_BUILD_TYPE=Release -DMCRF_BACKEND=sdl3 -DMCRF_GAME_SHELL=ON
	@emmake make -C build-wasm-game-sdl3 -j$(JOBS)
	@echo "Clean game SDL3-backend build complete! Files in build-wasm-game-sdl3/"

# The web suite and the key tests on the SDL3 web builds (test-wasm does the shim's).
test-wasm-sdl3:
	@$(MAKE) test-wasm WASM_TEST_BUILDS="build-playground-sdl3 build-wasm-game-sdl3" WASM_KEY_TEST_BUILD=build-playground-sdl3

# Profiling build (#345): RelWithDebInfo (-O2 -g) + frame pointers, self-contained
# in build-profile/ (lib/assets/scripts copied like the normal build). Suited to
# both Callgrind (deterministic, no perms) and perf (--call-graph fp).
profile:
	@echo "Building McRogueFace for profiling (RelWithDebInfo + frame pointers)..."
	@mkdir -p build-profile
	@cd build-profile && cmake .. \
		-DCMAKE_BUILD_TYPE=RelWithDebInfo \
		-DMCRF_PROFILE=ON && make -j$(JOBS)
	@echo "Profile build complete! Binary: build-profile/mcrogueface"

# Callgrind a headless benchmark script. Deterministic, exact instruction counts,
# no special permissions. Usage: make callgrind SCRIPT=tests/benchmarks/foo.py
# Output: callgrind.out (feed to callgrind_annotate).
SCRIPT ?= tests/benchmarks/issue_331_property_read_bench.py
callgrind: profile
	@echo "Running Callgrind on $(SCRIPT)..."
	@cd build-profile && valgrind --tool=callgrind \
		--callgrind-out-file=callgrind.out \
		./mcrogueface --headless --exec ../$(SCRIPT)
	@echo "Done. Annotate with: callgrind_annotate build-profile/callgrind.out | head -60"

# The Gauntlet: windowed full run, writes tests/benchmarks/baseline/gauntlet/latest.json.
# Runs inside a memory cgroup so a runaway trial is OOM-killed instead of the desktop
# (#469; an in-process RLIMIT_AS breaks GPU drivers). Needs systemd --user and a display.
GAUNTLET_MEM ?= 4G
gauntlet: linux
	@cd build && systemd-run --user --scope --quiet \
		-p MemoryMax=$(GAUNTLET_MEM) -p MemorySwapMax=0 \
		./mcrogueface ../tests/benchmarks/gauntlet/run_gauntlet.py

clean-profile:
	@echo "Cleaning profile build..."
	@rm -rf build-profile

asan:
	@echo "Building McRogueFace with ASan + UBSan..."
	@mkdir -p build-asan
	@cd build-asan && cmake .. \
		-DCMAKE_BUILD_TYPE=Debug \
		-DMCRF_TEST_HOOKS=ON \
		-DMCRF_DEBUG_PYTHON=ON \
		-DMCRF_SANITIZE_ADDRESS=ON \
		-DMCRF_SANITIZE_UNDEFINED=ON && make -j$(JOBS)
	@echo "ASan build complete! Output: build-asan/mcrogueface"

# malloc_context_size: the definition-time suppressions in asan.supp match a frame
# (_PyAST_Compile, ...) that a nested import puts deeper than the default 30 (#468).
asan-test: asan
	@echo "Running test suite under ASan + UBSan..."
	cd tests && MCRF_BUILD_DIR=../build-asan \
		MCRF_LIB_DIR=../__lib_debug \
		MCRF_TIMEOUT_MULTIPLIER=5 \
		PYTHONMALLOC=malloc \
		ASAN_OPTIONS="detect_leaks=1:halt_on_error=1:print_summary=1:malloc_context_size=64" \
		LSAN_OPTIONS="suppressions=$(CURDIR)/sanitizers/asan.supp" \
		UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1" \
		python3 run_tests.py -v -j $(TEST_JOBS) --sanitizer=asan --exclude=packaging

# Fuzzing targets (clang-18 + libFuzzer + ASan + UBSan).
# Design: ONE instrumented executable `mcrfpy_fuzz` that embeds CPython,
# registers the mcrfpy module, and dispatches each libFuzzer iteration to
# a Python `fuzz_one_input(data)` function loaded from the script named by
# the MCRF_FUZZ_TARGET env var. libFuzzer instruments the C++ engine code
# where all the #258-#278 bugs live. No atheris dependency.
FUZZ_TARGETS := grid_entity property_types anim_timer_scene maps_procgen fov pathfinding_behavior audio_dsp import_parsers texture_factory shader_bindings drawable_tree
FUZZ_SECONDS ?= 30

# Shared env for running the fuzz binary. PYTHONHOME points at the build-fuzz
# copy of the bundled stdlib (post-build copied into build-fuzz/lib/).
# ASAN_OPTIONS: leak detection disabled because libFuzzer intentionally holds
# inputs for its corpus; abort_on_error ensures crashes are loud and repro-able.
define FUZZ_ENV
MCRF_LIB_DIR=../__lib_debug \
PYTHONMALLOC=malloc \
PYTHONHOME=../__lib/Python \
ASAN_OPTIONS="detect_leaks=0:halt_on_error=1:abort_on_error=1:print_stacktrace=1" \
UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1"
endef

fuzz-build:
	@echo "Building mcrfpy_fuzz with libFuzzer + ASan (clang-18)..."
	@mkdir -p build-fuzz
	@cd build-fuzz && CC=clang-18 CXX=clang++-18 cmake .. \
		-DCMAKE_BUILD_TYPE=Debug \
		-DMCRF_DEBUG_PYTHON=ON \
		-DMCRF_SANITIZE_ADDRESS=ON \
		-DMCRF_SANITIZE_UNDEFINED=ON \
		-DMCRF_FUZZER=ON \
		-DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld && make -j$(JOBS) mcrfpy_fuzz
	@echo "Fuzz build complete! Output: build-fuzz/mcrfpy_fuzz"

fuzz: fuzz-build
	@for t in $(FUZZ_TARGETS); do \
		if [ ! -f tests/fuzz/fuzz_$$t.py ]; then \
			echo "SKIP: tests/fuzz/fuzz_$$t.py does not exist yet"; \
			continue; \
		fi; \
		echo "=== fuzzing $$t for $(FUZZ_SECONDS)s ==="; \
		mkdir -p tests/fuzz/corpora/$$t tests/fuzz/crashes; \
		( cd build-fuzz && $(FUZZ_ENV) MCRF_FUZZ_TARGET=$$t \
		  ./mcrfpy_fuzz \
		    -max_total_time=$(FUZZ_SECONDS) \
		    -artifact_prefix=../tests/fuzz/crashes/$$t- \
		    ../tests/fuzz/corpora/$$t ../tests/fuzz/seeds/$$t ) || exit 1; \
	done

fuzz-long: fuzz-build
	@test -n "$(TARGET)" || (echo "Usage: make fuzz-long TARGET=<name> SECONDS=<n>"; exit 1)
	@test -f tests/fuzz/fuzz_$(TARGET).py || (echo "No target: tests/fuzz/fuzz_$(TARGET).py"; exit 1)
	@mkdir -p tests/fuzz/corpora/$(TARGET) tests/fuzz/crashes
	@( cd build-fuzz && $(FUZZ_ENV) MCRF_FUZZ_TARGET=$(TARGET) \
	  ./mcrfpy_fuzz \
	    -max_total_time=$(or $(SECONDS),3600) \
	    -artifact_prefix=../tests/fuzz/crashes/$(TARGET)- \
	    ../tests/fuzz/corpora/$(TARGET) ../tests/fuzz/seeds/$(TARGET) )

fuzz-repro:
	@test -n "$(TARGET)" || (echo "Usage: make fuzz-repro TARGET=<name> CRASH=<path>"; exit 1)
	@test -n "$(CRASH)" || (echo "Usage: make fuzz-repro TARGET=<name> CRASH=<path>"; exit 1)
	@( cd build-fuzz && $(FUZZ_ENV) MCRF_FUZZ_TARGET=$(TARGET) \
	  ./mcrfpy_fuzz ../$(CRASH) )

clean-fuzz:
	@echo "Cleaning fuzz build and corpora..."
	@rm -rf build-fuzz tests/fuzz/corpora tests/fuzz/crashes

tsan:
	@echo "Building McRogueFace with TSan + free-threaded Python..."
	@echo "NOTE: Requires free-threaded debug Python: make python-tsan"
	@mkdir -p build-tsan
	@cd build-tsan && cmake .. \
		-DCMAKE_BUILD_TYPE=Debug \
		-DMCRF_FREE_THREADED_PYTHON=ON \
		-DMCRF_TEST_HOOKS=ON \
		-DMCRF_DEBUG_PYTHON=ON \
		-DMCRF_SANITIZE_THREAD=ON && make -j$(JOBS)
	@echo "TSan build complete! Output: build-tsan/mcrogueface"

tsan-test: tsan
	@echo "Running test suite under TSan..."
	cd tests && MCRF_BUILD_DIR=../build-tsan \
		MCRF_LIB_DIR=../__lib_tsan \
		MCRF_TIMEOUT_MULTIPLIER=$(TSAN_TIMEOUT_MULTIPLIER) \
		TSAN_OPTIONS="halt_on_error=1:second_deadlock_stack=1:suppressions=$(CURDIR)/sanitizers/tsan.supp" \
		python3 run_tests.py -v -j $(TEST_JOBS) --sanitizer=tsan --exclude=packaging

valgrind-test: debug
	@echo "Running test suite under Valgrind memcheck..."
	cd tests && MCRF_BUILD_DIR=../build-debug \
		MCRF_LIB_DIR=../__lib_debug \
		MCRF_TIMEOUT_MULTIPLIER=50 \
		PYTHONMALLOC=malloc \
		python3 run_tests.py -v -j $(TEST_JOBS) --valgrind --exclude=packaging

massif-test: debug
	@echo "Running heap profiling under Valgrind Massif..."
	@mkdir -p build-debug
	cd build-debug && valgrind --tool=massif \
		--massif-out-file=massif.out \
		--pages-as-heap=no \
		--detailed-freq=10 \
		--max-snapshots=100 \
		./mcrogueface --headless --exec ../tests/benchmarks/stress_test_suite.py
	@echo "Massif output: build-debug/massif.out"
	@echo "View with: ms_print build-debug/massif.out"

analyze:
	@echo "Running cppcheck static analysis..."
	cppcheck --enable=warning,performance,portability \
		--suppress=missingIncludeSystem \
		--suppress=unusedFunction \
		--suppress=noExplicitConstructor \
		--suppress=missingOverride \
		--inline-suppr \
		-I src/ -I deps/ -I deps/cpython -I deps/Python \
		-I src/platform -I src/3d -I src/tiled -I src/ldtk -I src/audio \
		--std=c++20 \
		--quiet \
		src/ 2>&1
	@echo "Static analysis complete."

clean-debug:
	@echo "Cleaning debug/sanitizer builds..."
	@rm -rf build-debug build-asan build-tsan build-fuzz build-hooks

# Packaging targets using tools/package.sh
package-windows: windows
	@./tools/package.sh windows

package-linux: linux
	@./tools/package.sh linux

package-all: windows linux
	@./tools/package.sh all

# The SDL3 backend's packages (#731), beside the SFML ones until it is the default (B9). Same
# runtime definition (runtime.py: the binary's library closure); only the build directories
# and the output directory differ, so the two never overwrite each other's archives.
package-linux-sdl3: sdl3
	@BUILD_DIR=build-sdl3 DIST_DIR=dist/sdl3 ./tools/package.sh linux

package-windows-sdl3: windows-sdl3 sdl3
	@BUILD_DIR=build-sdl3 WINDOWS_BUILD_DIR=build-windows-sdl3 DIST_DIR=dist/sdl3 ./tools/package.sh windows

# The release web zip (#474): flat, index.html at the root, from the game-shell build.
# What it contains is defined once, in mcrf_project.runtime.web_archive. First, the licence
# gate on what the .wasm links (the build's link map against THIRD_PARTY_LICENSES.md's Web rows):
# a .wasm cannot be read for it afterwards, so it runs here, before the zip exists.
package-web: linux wasm-game
	@python3 tools/license_notices.py build-wasm-game web-build
	@./build/mcrogueface -m mcrf_project package-web --build build-wasm-game \
		--version "$$(tools/version.sh)" --out dist

# The SDL3 backend's web zip (#731), beside the shim's until the default flips (B9): the same
# definition and gate, from the SDL3 game-shell build, packaged by the SDL3 engine, into dist/sdl3.
package-web-sdl3: sdl3 wasm-game-sdl3
	@python3 tools/license_notices.py build-wasm-game-sdl3 web-build
	@./build-sdl3/mcrogueface -m mcrf_project package-web --build build-wasm-game-sdl3 \
		--version "$$(tools/version.sh)" --out dist/sdl3

# Emscripten / WebAssembly targets
# Requires: source ~/emsdk/emsdk_env.sh (or wherever your emsdk is installed)
#
# For iterative development, configure once then rebuild:
#   source ~/emsdk/emsdk_env.sh && emmake make -C build-emscripten
#
wasm:
	@if ! command -v emcmake >/dev/null 2>&1; then \
		echo "Error: emcmake not found. Run 'source ~/emsdk/emsdk_env.sh' first."; \
		exit 1; \
	fi
	@if [ ! -f build-emscripten/Makefile ]; then \
		echo "Configuring WebAssembly build (full game)..."; \
		mkdir -p build-emscripten; \
		cd build-emscripten && emcmake cmake .. \
			-DCMAKE_BUILD_TYPE=Release \
			-DMCRF_SDL2=ON; \
	fi
	@echo "Building McRogueFace for WebAssembly..."
	@emmake make -C build-emscripten -j$(JOBS)
	@echo "WebAssembly dev build complete (game + REPL console)! Files in build-emscripten/"
	@echo "Run 'make serve-dev' to test locally. For the clean shipped game, use 'make wasm-game' + 'make serve'."

playground:
	@if ! command -v emcmake >/dev/null 2>&1; then \
		echo "Error: emcmake not found. Run 'source ~/emsdk/emsdk_env.sh' first."; \
		exit 1; \
	fi
	@if [ ! -f build-playground/Makefile ]; then \
		echo "Configuring Playground build..."; \
		mkdir -p build-playground; \
		cd build-playground && emcmake cmake .. \
			-DCMAKE_BUILD_TYPE=Release \
			-DMCRF_SDL2=ON \
			-DMCRF_PLAYGROUND=ON; \
	fi
	@echo "Building McRogueFace Playground for WebAssembly..."
	@emmake make -C build-playground -j$(JOBS)
	@echo "Playground build complete! Files in build-playground/"
	@echo "Run 'make serve-playground' to test locally"

serve:
	@echo "Serving the clean game build (build-wasm-game) at http://localhost:8080"
	@echo "(Run 'make wasm-game' first if it is not built. For the REPL dev build, use 'make serve-dev'.)"
	@echo "Press Ctrl+C to stop"
	@cd build-wasm-game && python3 -m http.server 8080

serve-dev:
	@echo "Serving the wasm DEV build with REPL console (build-emscripten) at http://localhost:8080"
	@echo "(Run 'make wasm' first if it is not built.)"
	@echo "Press Ctrl+C to stop"
	@cd build-emscripten && python3 -m http.server 8080

serve-playground:
	@echo "Serving Playground build at http://localhost:8080"
	@echo "Press Ctrl+C to stop"
	@cd build-playground && python3 -m http.server 8080

# Copy the built playground into the site checkout's /playground/ so a Jekyll
# rebuild + push ships it. index.html is the directory-served copy of
# mcrogueface.html (GitHub Pages serves index.html at /playground/).
# Requires 'make playground' first; SITE_DIR points at the mcrogueface.github.io checkout.
deploy-playground:
	@test -f build-playground/mcrogueface.wasm || { \
		echo "Error: build-playground/mcrogueface.wasm not found. Run 'make playground' first."; exit 1; }
	@test -d "$(SITE_DIR)/playground" || { \
		echo "Error: $(SITE_DIR)/playground not found (SITE_DIR=$(SITE_DIR))."; exit 1; }
	@echo "Deploying build-playground/ -> $(SITE_DIR)/playground/"
	@cp build-playground/mcrogueface.data build-playground/mcrogueface.js \
		build-playground/mcrogueface.wasm build-playground/mcrogueface.html \
		"$(SITE_DIR)/playground/"
	@cp build-playground/mcrogueface.html "$(SITE_DIR)/playground/index.html"
	@echo "Deployed. Next: rebuild Jekyll in $(SITE_DIR) and commit/push the updated /playground/ binaries."

# Host-side headless-browser tests for the WASM playground (#239). Separate
# from the mcrfpy test suite; needs a Playwright venv (make test-wasm-setup).
WASM_TEST_VENV ?= .venv-wasmtest
test-wasm-setup:
	@python3 -m venv $(WASM_TEST_VENV)
	@$(WASM_TEST_VENV)/bin/pip install --quiet --upgrade pip playwright pillow numpy
	@$(WASM_TEST_VENV)/bin/python -m playwright install chromium-headless-shell
	@echo "WASM test env ready in $(WASM_TEST_VENV)/. Run 'make test-wasm' / 'make test-wasm-diff'."

# Both web builds: the playground (the docs site's REPL) and the game build that the
# release WASM zip ships (#473). Override to test one: make test-wasm WASM_TEST_BUILDS=build-wasm-game
WASM_TEST_BUILDS ?= build-playground build-wasm-game
WASM_KEY_TEST_BUILD ?= build-playground
test-wasm:
	@test -x $(WASM_TEST_VENV)/bin/python || { \
		echo "Playwright venv missing. Run 'make test-wasm-setup' first."; exit 1; }
	@for d in $(WASM_TEST_BUILDS); do \
		test -f $$d/mcrogueface.html || { \
			echo "$$d not built. Run 'make playground' / 'make wasm-game' first."; exit 1; }; \
	done
	@for d in $(WASM_TEST_BUILDS); do \
		echo "=== $$d ==="; \
		$(WASM_TEST_VENV)/bin/python tests/wasm/run_wasm_tests.py --build-dir $$d $(if $(JUNIT_DIR),--junit $(abspath $(JUNIT_DIR))/wasm-$$d.xml) || exit 1; \
	done
	@echo "=== $(WASM_KEY_TEST_BUILD): key input (#495 #496 #497 #503) ==="
	@$(WASM_TEST_VENV)/bin/python tests/wasm/run_wasm_key_tests.py --build-dir $(WASM_KEY_TEST_BUILD)

# #388: cross-backend screenshot diff. Renders the snippet corpus on web (SDL2/
# WebGL) in headless Chromium and diffs each frame against the desktop-headless
# oracle from `make snippet-shots`. Needs both oracles and a built playground.
test-wasm-diff:
	@test -x $(WASM_TEST_VENV)/bin/python || { \
		echo "Playwright venv missing. Run 'make test-wasm-setup' first."; exit 1; }
	@test -f build-playground/mcrogueface.html || { \
		echo "Playground not built. Run 'make playground' first."; exit 1; }
	@test -d snippet-shots || { \
		echo "No oracle shots. Run 'make snippet-shots' first."; exit 1; }
	@$(WASM_TEST_VENV)/bin/python tests/wasm/snippet_diff.py $(SNIPPETS)

# WASM_GAME_SCRIPTS=dir preloads that directory as /scripts instead of src/scripts (first
# configure only). The default, src/scripts, is the engine's welcome scene (#703).
wasm-game:
	@if ! command -v emcmake >/dev/null 2>&1; then \
		echo "Error: emcmake not found. Run 'source ~/emsdk/emsdk_env.sh' first."; \
		exit 1; \
	fi
	@if [ ! -f build-wasm-game/Makefile ]; then \
		echo "Configuring WebAssembly game build (fullscreen, no REPL)..."; \
		mkdir -p build-wasm-game; \
		cd build-wasm-game && emcmake cmake .. \
			-DCMAKE_BUILD_TYPE=Release \
			-DMCRF_SDL2=ON \
			-DMCRF_GAME_SHELL=ON \
			$(if $(WASM_GAME_SCRIPTS),-DMCRF_SCRIPTS_DIR=$(abspath $(WASM_GAME_SCRIPTS))); \
	fi
	@echo "Building McRogueFace game for WebAssembly..."
	@emmake make -C build-wasm-game -j$(JOBS)
	@echo "Clean game build complete (no REPL console)! Files in build-wasm-game/"
	@echo "Run 'make serve' (or 'make serve-game') to test locally"

serve-game:
	@echo "Serving game build at http://localhost:8080"
	@echo "Press Ctrl+C to stop"
	@cd build-wasm-game && python3 -m http.server 8080

wasm-demo:
	@if ! command -v emcmake >/dev/null 2>&1; then \
		echo "Error: emcmake not found. Run 'source ~/emsdk/emsdk_env.sh' first."; \
		exit 1; \
	fi
	@if [ ! -f build-wasm-demo/Makefile ]; then \
		echo "Configuring WebAssembly demo build..."; \
		mkdir -p build-wasm-demo; \
		cd build-wasm-demo && emcmake cmake .. \
			-DCMAKE_BUILD_TYPE=Release \
			-DMCRF_SDL2=ON \
			-DMCRF_DEMO=ON \
			-DMCRF_GAME_SHELL=ON; \
	fi
	@echo "Building McRogueFace demo for WebAssembly..."
	@emmake make -C build-wasm-demo -j$(JOBS)
	@cp web/index.html build-wasm-demo/index.html
	@echo "Demo build complete! Files in build-wasm-demo/"
	@echo "Run 'make serve-demo' to test locally"

serve-demo:
	@echo "Serving demo build at http://localhost:8080"
	@echo "Press Ctrl+C to stop"
	@cd build-wasm-demo && python3 -m http.server 8080

clean-wasm:
	@echo "Cleaning Emscripten builds..."
	@rm -rf build-emscripten build-playground build-wasm-game build-wasm-demo build-wasm-debug build-playground-debug

wasm-debug:
	@if ! command -v emcmake >/dev/null 2>&1; then \
		echo "Error: emcmake not found. Run 'source ~/emsdk/emsdk_env.sh' first."; \
		exit 1; \
	fi
	@if [ ! -f build-wasm-debug/Makefile ]; then \
		echo "Configuring WebAssembly debug build (DWARF + source maps)..."; \
		mkdir -p build-wasm-debug; \
		cd build-wasm-debug && emcmake cmake .. \
			-DCMAKE_BUILD_TYPE=Debug \
			-DMCRF_SDL2=ON \
			-DMCRF_WASM_DEBUG=ON; \
	fi
	@echo "Building McRogueFace for WebAssembly (debug)..."
	@emmake make -C build-wasm-debug -j$(JOBS)
	@echo "Debug WASM build complete! Files in build-wasm-debug/"
	@echo "Debug artifacts: .wasm.map (source map), .symbols (symbol map)"
	@echo "Run 'make serve-wasm-debug' to test locally"

serve-wasm-debug:
	@echo "Serving debug WASM build at http://localhost:8080"
	@echo "Press Ctrl+C to stop"
	@cd build-wasm-debug && python3 -m http.server 8080

playground-debug:
	@if ! command -v emcmake >/dev/null 2>&1; then \
		echo "Error: emcmake not found. Run 'source ~/emsdk/emsdk_env.sh' first."; \
		exit 1; \
	fi
	@if [ ! -f build-playground-debug/Makefile ]; then \
		echo "Configuring Playground debug build (DWARF + source maps)..."; \
		mkdir -p build-playground-debug; \
		cd build-playground-debug && emcmake cmake .. \
			-DCMAKE_BUILD_TYPE=Debug \
			-DMCRF_SDL2=ON \
			-DMCRF_PLAYGROUND=ON \
			-DMCRF_WASM_DEBUG=ON; \
	fi
	@echo "Building McRogueFace Playground for WebAssembly (debug)..."
	@emmake make -C build-playground-debug -j$(JOBS)
	@echo "Playground debug build complete! Files in build-playground-debug/"
	@echo "Run 'make serve-playground-debug' to test locally"

serve-playground-debug:
	@echo "Serving debug Playground build at http://localhost:8080"
	@echo "Press Ctrl+C to stop"
	@cd build-playground-debug && python3 -m http.server 8080

# Cut a release (#475): bump, test, docs, packages + smoke tests, commit, tag (last),
# site, bump to NEXT_VERSION. See tools/release.sh. It never pushes or publishes.
release:
ifndef VERSION
	$(error Usage: make release VERSION=x.y.z [NEXT_VERSION=x.y.z-dev])
endif
	@SITE_DIR="$(SITE_DIR)" tools/release.sh "$(VERSION)" "$(NEXT_VERSION)"
