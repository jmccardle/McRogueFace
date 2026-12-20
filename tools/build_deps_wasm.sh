#!/usr/bin/env bash
#
# Build the Emscripten inputs CMakeLists.txt links a web build against, in the
# places it looks for them. Needs an active emsdk (source emsdk_env.sh).
#
#   __lib_wasm/sdl3/                               SDL3 + SDL3_mixer, static, from modules/SDL and
#                                                  modules/SDL_mixer (#731; not Emscripten's ports)
#   modules/libtcod-headless/build-emscripten/     libtcod.a plus its fetched
#                                                  lodepng-c and utf8proc builds
#   __lib_wasm/ghostty-vt/                         libghostty-vt static archive (Zig, via build_libghostty.sh)
#   modules/cpython/cross-build/wasm32-emscripten/ via tools/build_python_wasm.sh
#
# Each step is skipped when its output exists; --clean rebuilds libtcod.
# --submodules-only initializes the submodules and stops: a CI job runs it before
# restoring cached build outputs, which live inside those submodule directories.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
JOBS="$(nproc 2>/dev/null || echo 4)"
CLEAN=0
SUBMODULES_ONLY=0
case "${1:-}" in
    "") ;;
    --clean) CLEAN=1 ;;
    --submodules-only) SUBMODULES_ONLY=1 ;;
    *) echo "usage: $0 [--clean | --submodules-only]" >&2; exit 2 ;;
esac

log() { echo "== build_deps_wasm: $*"; }

if [ "$SUBMODULES_ONLY" -eq 0 ] && ! command -v emcmake >/dev/null 2>&1; then
    echo "ERROR: emcmake not found -- source emsdk_env.sh first" >&2
    exit 1
fi

# --- emsdk version (#512) -----------------------------------------------------
# The toolchain releases are built and tested with (tools/release.sh, CI's web job,
# EMSDK_VERSION in .gitea/workflows/ci.yaml). Others may work, but newer ones have broken
# things before (6.0.12 hides Module.calledRun, which tests/wasm waits on). A mismatch is
# reported, not refused: the build is still yours to try.
EMSDK_PIN="5.0.0"
if [ "$SUBMODULES_ONLY" -eq 0 ]; then
    EMCC_VERSION="$(emcc --version 2>/dev/null | head -1 | sed -n 's/.*) \([0-9][0-9.]*\).*/\1/p')"
    if [ "$EMCC_VERSION" != "$EMSDK_PIN" ]; then
        echo "WARNING: active emsdk is ${EMCC_VERSION:-unknown}; McRogueFace pins $EMSDK_PIN." >&2
        echo "         To match: ~/emsdk/emsdk install $EMSDK_PIN && ~/emsdk/emsdk activate $EMSDK_PIN" >&2
        echo "         && source ~/emsdk/emsdk_env.sh; outputs built by another emcc must be rebuilt." >&2
    else
        log "emsdk $EMCC_VERSION (pinned)"
    fi
fi

cd "$PROJECT_ROOT"
# Every submodule the web build reads: SFML (the sfml backend over the shim), SDL and
# SDL_mixer (the sdl3 backend), libtcod, CPython, and the header-only RapidXML and json the
# engine includes on every backend.
git submodule update --init --depth 1 --jobs 6 modules/SFML modules/libtcod-headless modules/cpython \
    modules/RapidXML modules/json modules/ghostty modules/SDL modules/SDL_mixer
git -C modules/libtcod-headless submodule update --init --depth 1 src/vendor/utf8proc
[ "$SUBMODULES_ONLY" -eq 1 ] && exit 0

# --- deps/ include links ----------------------------------------------------
# CMakeLists.txt finds the wasm CPython build and the libtcod headers through
# deps/, which tools/build_deps.sh links for the native build. A web-only
# checkout (CI's web job) never runs that, so link the ones the web build reads.
mkdir -p deps
ln -sfn ../modules/cpython deps/cpython
ln -sfn ../modules/cpython/Include deps/Python
ln -sfn ../modules/libtcod-headless/src/libtcod deps/libtcod
ln -sfn ../modules/SDL/include/SDL3 deps/SDL3
ln -sfn ../modules/SDL_mixer/include/SDL3_mixer deps/SDL3_mixer
# stb_image / stb_image_write are in the tree (src/render/stb/, #731); the old link into SFML's
# copy is not used by anything.
if [ -L deps/stb ]; then rm deps/stb; fi

# --- SDL3 + SDL3_mixer (#731) -------------------------------------------------
# Static, from the same submodules as the desktop builds: Emscripten's SDL3 port is an older,
# experimental SDL and it has no SDL3_mixer (plan-731 section 2.4). The engine links them
# through their CMake package files in __lib_wasm/sdl3 (CMakeLists.txt, MCRF_BACKEND=sdl3).
# shellcheck source=tools/sdl3_common.sh
. "$SCRIPT_DIR/sdl3_common.sh"
sdl3_check_pins "$PROJECT_ROOT"
SDL3_PREFIX="$PROJECT_ROOT/__lib_wasm/sdl3"
SDL3_BUILD="$PROJECT_ROOT/build-wasm-deps"
SDL3_STAMP="$(git -C modules/SDL rev-parse HEAD) $(git -C modules/SDL_mixer rev-parse HEAD) $(cat "$SCRIPT_DIR/sdl3_common.sh" "$SCRIPT_DIR/build_deps_wasm.sh" | sha256sum | cut -c1-16) $(emcc --version | head -1)"
if [ "$CLEAN" -eq 1 ] || [ "$(cat "$SDL3_PREFIX/.stamp" 2>/dev/null)" != "$SDL3_STAMP" ]; then
    log "SDL3 ($SDL3_TAG)"
    rm -rf "$SDL3_BUILD/sdl3" "$SDL3_BUILD/sdl3-mixer" "$SDL3_PREFIX"
    mkdir -p "$SDL3_BUILD"
    emcmake cmake -S modules/SDL -B "$SDL3_BUILD/sdl3" "${SDL3_CMAKE_COMMON[@]}" \
        -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_OPENGLES=ON \
        -DCMAKE_INSTALL_PREFIX="$SDL3_PREFIX" > "$SDL3_BUILD/sdl3-configure.log" 2>&1 \
        || { tail -40 "$SDL3_BUILD/sdl3-configure.log"; exit 1; }
    sdl3_assert_config "$SDL3_BUILD/sdl3/include-config-release/build_config/SDL_build_config.h" web \
        "${SDL3_FEATURES_WEB[@]}"
    cmake --build "$SDL3_BUILD/sdl3" -j"$JOBS" > "$SDL3_BUILD/sdl3/build.log" 2>&1 \
        || { tail -40 "$SDL3_BUILD/sdl3/build.log"; exit 1; }
    cmake --install "$SDL3_BUILD/sdl3" > /dev/null

    log "SDL3_mixer ($SDL3_MIXER_TAG)"
    emcmake cmake -S modules/SDL_mixer -B "$SDL3_BUILD/sdl3-mixer" "${SDL3_MIXER_CMAKE_COMMON[@]}" \
        -DBUILD_SHARED_LIBS=OFF -DSDL3_DIR="$SDL3_PREFIX/lib/cmake/SDL3" \
        -DCMAKE_INSTALL_PREFIX="$SDL3_PREFIX" > "$SDL3_BUILD/sdl3-mixer-configure.log" 2>&1 \
        || { tail -40 "$SDL3_BUILD/sdl3-mixer-configure.log"; exit 1; }
    sdl3_assert_mixer_cache "$SDL3_BUILD/sdl3-mixer/CMakeCache.txt"
    cmake --build "$SDL3_BUILD/sdl3-mixer" -j"$JOBS" > "$SDL3_BUILD/sdl3-mixer/build.log" 2>&1 \
        || { tail -40 "$SDL3_BUILD/sdl3-mixer/build.log"; exit 1; }
    cmake --install "$SDL3_BUILD/sdl3-mixer" > /dev/null
    for f in lib/libSDL3.a lib/libSDL3_mixer.a; do
        [ -f "$SDL3_PREFIX/$f" ] || { echo "ERROR: SDL3 web build did not produce $f" >&2; exit 1; }
    done
    echo "$SDL3_STAMP" > "$SDL3_PREFIX/.stamp"
else
    log "SDL3 + SDL3_mixer already built (skip)"
fi

# --- libtcod ----------------------------------------------------------------
# CMakeLists.txt links build-emscripten/libtcod.a and the FetchContent builds
# under build-emscripten/_deps/, so lodepng and utf8proc stay "ON" (fetched),
# not vendored as in the native build. ZLIB=OFF: zlib's own CMake build adds a
# SHARED library, which Emscripten refuses, and the engine uses none of
# libtcod's zlib features (TCOD_zip, REXPaint).
B="$PROJECT_ROOT/modules/libtcod-headless/build-emscripten"
if [ "$CLEAN" -eq 1 ] || [ ! -f "$B/libtcod.a" ]; then
    log "libtcod"
    [ "$CLEAN" -eq 1 ] && rm -rf "$B"
    emcmake cmake -S modules/libtcod-headless -B "$B" -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_SHARED_LIBS=OFF -DLIBTCOD_SDL3=OFF -DLIBTCOD_ZLIB=OFF > /dev/null
    cmake --build "$B" -j"$JOBS" > "$B/build.log" 2>&1 || { tail -30 "$B/build.log"; exit 1; }
    for f in libtcod.a _deps/lodepng-c-build/liblodepng-c.a _deps/utf8proc-build/libutf8proc.a; do
        [ -f "$B/$f" ] || { echo "ERROR: libtcod build did not produce $f" >&2; exit 1; }
    done
else
    log "libtcod already built (skip)"
fi

# --- libghostty-vt ----------------------------------------------------------
# Built by Zig (wasm32-emscripten), not by emcc; the archive is linked into the engine.
"$SCRIPT_DIR/build_libghostty.sh" wasm $([ "$CLEAN" -eq 1 ] && echo --clean)

# --- CPython ----------------------------------------------------------------
if ls modules/cpython/cross-build/wasm32-emscripten/build/python/libpython3.*.a >/dev/null 2>&1; then
    log "CPython already built (skip)"
else
    log "CPython"
    "$SCRIPT_DIR/build_python_wasm.sh"
fi
