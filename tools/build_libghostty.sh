#!/usr/bin/env bash
#
# Build libghostty-vt (Ghostty's terminal emulator core, MIT) from modules/ghostty as a
# STATIC library for one target, and stage it where CMakeLists.txt looks for it. Called by
# build_deps.sh, build_deps_windows.sh and build_deps_wasm.sh; also usable alone.
#
# Usage:
#   tools/build_libghostty.sh native    # -> __lib_static/ghostty-vt/{include,lib}  (host arch, glibc)
#   tools/build_libghostty.sh windows   # -> __lib_windows/ghostty-vt/{include,lib}  (x86_64-windows-gnu)
#   tools/build_libghostty.sh wasm      # -> __lib_wasm/ghostty-vt/{include,lib}     (wasm32-emscripten)
#   tools/build_libghostty.sh linux-aarch64 --dest=DIR   # cross-build (also linux-x86_64): needs
#                                       # that arch's gcc (aarch64-linux-gnu-gcc) for the link gate;
#                                       # --dest is required unless the arch is the host's (= native)
#   add --clean to rebuild from scratch; --dest=DIR to stage somewhere else; --zig-only to just
#   provision Zig and print its path
#
# Why not in __lib/: the build copies all of __lib/ next to the executable and packages it.
# libghostty-vt is linked statically, so its archive is a build input, not a runtime file.
#
# Target CPU: the native archive is built for the baseline of the host's architecture
# (x86_64 or aarch64, glibc), never for the build machine's own CPU: a cached or packaged
# archive must run on other machines. All targets are built with -Dstrip=true (no debug
# info, no build-host paths in the shipped binary).
#
# Zig: libghostty-vt is built with Zig, and its build stops on anything but 0.17.x; we pin
# 0.17.1 exactly. In order:
#   1. $ZIG (a path, or a bare name looked up on PATH): must be exactly ZIG_VERSION, else error.
#   2. a `zig` on PATH that is exactly ZIG_VERSION.
#   3. otherwise (including a PATH zig of another version, which is ignored with a message)
#      the official tarball for this host (x86_64 or aarch64 Linux, by `uname -m`) is
#      downloaded into build-deps/ (gitignored), checked against a pinned sha256 (from
#      ziglang.org/download/index.json) and unpacked. Any other host: set ZIG=.
# Nothing falls back to a different Zig version. Zig is only needed when a build is due: an
# up-to-date staged archive (stamp) is accepted without touching Zig or the network.
#
# Network: Ghostty's Zig package dependencies are fetched over https during the build.
# `zig build --fetch` does not pull the lazy dependencies this target needs (they are only
# resolved while the build runs), so the fetch is not a separate step: the zig build is run
# up to 3 times, and a failed run is repeated ONLY when its log shows a network-fetch error
# (each failure is printed). Packages already fetched are kept between runs, so a repeat
# resumes. Any other failure is final. Caches, all under build-deps/ (gitignored; nothing is
# written inside modules/ghostty): zig-global-cache (or $ZIG_GLOBAL_CACHE_DIR), zig-pkg
# (fetched packages), ghostty-cache-<target>. CI caches build-deps/dl, zig-global-cache and
# zig-pkg; a warm run does no network fetches.
#
# Runtime helpers and the link gate (#708, #716): Zig's compiler_rt is not shipped, because its
# weak memcpy/memset/strlen/... would capture the engine's own calls. The helpers it also
# carries (128-bit integer, soft-float) must then come from the target's runtime (libgcc, libc,
# ...). Where that runtime lacks one, compiler_rt is kept reduced to exactly those helpers,
# every other global made local. The list is derived with nm from the target's own runtime
# libraries, never written down. Since our fork stopped bundling Zig's UBSan runtime in
# ReleaseFast (#716), that list is empty on every target: the f80/f128 helpers such as
# __extendxftf2 (absent from aarch64 libgcc) were referenced only by that runtime's value
# formatting. The step is kept because it is generic and does nothing when nothing is missing.
# After the repack, a gate fails the build if any symbol the archive leaves undefined is not
# defined by those libraries, if the archive exports a C library function, or if it defines
# any sanitizer runtime entry point (__ubsan_handle_*, __asan_*, ...: weak definitions the
# engine's own sanitizer calls would bind to instead of libubsan/libasan, #716). wasm gets only
# the sanitizer check and an __extendxftf2 check (see the wasm target below).
#
# Rebuilt when the submodule commit, the target flags, Zig's version or this script change
# (a stamp beside the output). Uncommitted edits inside modules/ghostty do not change the
# stamp: use --clean after making them.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SCRIPT="$SCRIPT_DIR/build_libghostty.sh"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

ZIG_VERSION=0.17.1
# Official tarballs, one per Linux host arch; sha256 from https://ziglang.org/download/index.json
# ("0.17.1" -> "<arch>-linux" -> "shasum").
declare -A ZIG_SHA256S=(
    [x86_64]=3581863e3cbcfd0fce0efc682ce7e9e93da96668a977791d356a26d2a7e9b17a
    [aarch64]=a1546d5646eb184437918d6635ca6b762a0e889eac09cef720ee7a1ed3fe7795
)

DEPS_DIR="$ROOT/build-deps"
export ZIG_GLOBAL_CACHE_DIR="${ZIG_GLOBAL_CACHE_DIR:-$DEPS_DIR/zig-global-cache}"
FETCH_TRIES=3

die() { echo "ERROR: $*" >&2; exit 1; }
log() { echo "=== $* ==="; }

TARGET=""; CLEAN=0; ZIG_ONLY=0; DEST_ARG=""
for arg in "$@"; do
    case "$arg" in
        native|windows|wasm|linux-x86_64|linux-aarch64) TARGET="$arg" ;;
        --clean) CLEAN=1 ;;
        --zig-only) ZIG_ONLY=1 ;;
        --dest=?*) DEST_ARG="${arg#--dest=}" ;;
        --help|-h) sed -n '2,/^$/p' "$0"; exit 0 ;;
        *) die "unknown argument: $arg" ;;
    esac
done

# --- Zig --------------------------------------------------------------------
zig_version_of() { "$1" version 2>/dev/null || true; }

provision_zig() {
    if [ -n "${ZIG:-}" ]; then
        local explicit; explicit="$(command -v "$ZIG" || true)"
        [ -n "$explicit" ] && [ -x "$explicit" ] || die "ZIG=$ZIG is not an executable file or a command on PATH"
        [ "$(zig_version_of "$explicit")" = "$ZIG_VERSION" ] \
            || die "ZIG=$ZIG is Zig '$(zig_version_of "$explicit")'; libghostty-vt needs exactly $ZIG_VERSION"
        ZIG="$explicit"
        return
    fi
    if command -v zig >/dev/null 2>&1; then
        local found; found="$(command -v zig)"
        if [ "$(zig_version_of "$found")" = "$ZIG_VERSION" ]; then
            ZIG="$found"
            return
        fi
        echo "note: ignoring $found (Zig '$(zig_version_of "$found")'); libghostty-vt needs exactly $ZIG_VERSION, using the pinned download"
    fi
    local host_arch; host_arch="$(uname -m)"
    [ "$(uname -s)" = "Linux" ] && [ -n "${ZIG_SHA256S[$host_arch]:-}" ] \
        || die "no Zig $ZIG_VERSION on PATH, and a download is pinned only for x86_64 and aarch64 Linux (this host: $(uname -s)-$host_arch); install Zig $ZIG_VERSION and set ZIG="
    local ZIG_SHA256="${ZIG_SHA256S[$host_arch]}"
    local ZIG_ARCHIVE="zig-$host_arch-linux-$ZIG_VERSION.tar.xz"
    local ZIG_URL="https://ziglang.org/download/$ZIG_VERSION/$ZIG_ARCHIVE"
    local home="$DEPS_DIR/zig-$ZIG_VERSION" archive="$DEPS_DIR/dl/$ZIG_ARCHIVE"
    if [ ! -x "$home/zig" ]; then
        command -v curl >/dev/null || die "curl not found"
        command -v sha256sum >/dev/null || die "sha256sum not found"
        command -v xz >/dev/null || die "xz not found (apt install xz-utils)"
        mkdir -p "$DEPS_DIR/dl"
        if [ ! -f "$archive" ]; then
            log "Downloading $ZIG_URL"
            rm -f "$archive.part"
            curl -fsSL --retry 3 --retry-delay 5 -o "$archive.part" "$ZIG_URL"
            mv "$archive.part" "$archive"
        fi
        if ! echo "$ZIG_SHA256  $archive" | sha256sum -c - >/dev/null; then
            rm -f "$archive"
            die "$ZIG_ARCHIVE does not match its pinned sha256 $ZIG_SHA256; deleted it"
        fi
        rm -rf "$home" "$home.tmp"
        mkdir -p "$home.tmp"
        tar -xJf "$archive" -C "$home.tmp" --strip-components=1
        mv "$home.tmp" "$home"
    fi
    ZIG="$home/zig"
    [ "$(zig_version_of "$ZIG")" = "$ZIG_VERSION" ] || die "$ZIG reports '$(zig_version_of "$ZIG")', expected $ZIG_VERSION"
}

if [ "$ZIG_ONLY" -eq 1 ]; then provision_zig; echo "$ZIG"; exit 0; fi
[ -n "$TARGET" ] || die "usage: build_libghostty.sh native|windows|wasm|linux-x86_64|linux-aarch64 [--dest=DIR] [--clean]"

# --- Target -----------------------------------------------------------------
# RT_CC: the C compiler that links this archive into the engine; RT_LIBS: the runtime
# libraries it links by default (plus what CMakeLists.txt adds), looked up through RT_CC.
# Their symbols are what the archive may leave undefined (see the gate below). RT_LIBC:
# those of them that are the C library, whose functions the archive must never define.
HOST_ARCH="$(uname -m)"
case "$TARGET" in linux-*) [ "${TARGET#linux-}" = "$HOST_ARCH" ] && TARGET=native ;; esac
ARCHIVE_NAME="libghostty-vt.a"
case "$TARGET" in
    native|linux-*)
        if [ "$TARGET" = native ]; then
            case "$HOST_ARCH" in
                x86_64|aarch64) ARCH="$HOST_ARCH" ;;
                *) die "unsupported host architecture $HOST_ARCH (x86_64 and aarch64 only)" ;;
            esac
            DEST="$ROOT/__lib_static/ghostty-vt"
            RT_CC="${CC:-cc}"; BINUTILS=""
        else
            ARCH="${TARGET#linux-}"
            [ -n "$DEST_ARG" ] || die "$TARGET is a cross-build on this $HOST_ARCH host: give --dest=DIR (__lib_static/ holds the host build's archive)"
            DEST=""
            RT_CC="$ARCH-linux-gnu-gcc"; BINUTILS="$ARCH-linux-gnu-"
        fi
        RT_LIBC=(libc.so.6 libm.so.6)
        RT_LIBS=("${RT_LIBC[@]}" libgcc.a libgcc_s.so.1 libstdc++.so.6)
        ZIG_ARGS=("-Dtarget=$ARCH-linux-gnu" -Dcpu=baseline -Dstrip=true -Doptimize=ReleaseFast) ;;
    windows)
        DEST="$ROOT/__lib_windows/ghostty-vt"
        ARCHIVE_NAME="ghostty-vt-static.lib"
        # The toolchain of cmake/toolchains/mingw-w64-x86_64.cmake; its default libraries
        # (`-dumpspecs`: mingw32, gcc, gcc_eh, mingwex, msvcrt, kernel32) and ntdll.
        RT_CC=x86_64-w64-mingw32-gcc-posix; BINUTILS=x86_64-w64-mingw32-
        RT_LIBC=(libmingwex.a libmsvcrt.a)
        RT_LIBS=("${RT_LIBC[@]}" libmingw32.a libgcc.a libgcc_eh.a libkernel32.a libntdll.a)
        ZIG_ARGS=(-Dtarget=x86_64-windows-gnu -Dcpu=baseline -Dstrip=true -Doptimize=ReleaseFast) ;;
    wasm)
        DEST="$ROOT/__lib_wasm/ghostty-vt"
        # No runtime-resolution gate: the archive's undefined symbols are resolved by
        # emscripten's sysroot libraries and its JS library at link time, not by a list of
        # libraries we can read here, and llvm-objcopy cannot localize wasm symbols (so
        # compiler_rt could not be reduced anyway). The archive must still define no
        # sanitizer entry point, and must not reference __extendxftf2: emscripten's
        # compiler-rt lacks it (no x87 on wasm). Before #716 it was referenced by Zig's
        # bundled UBSan runtime, and the link worked only because wasm-ld's --gc-sections
        # dropped those unused handlers (with --no-gc-sections it failed). Checked with
        # emnm, emscripten's llvm-nm.
        RT_CC=""; BINUTILS=""; RT_LIBS=(); RT_LIBC=(); NM=emnm
        ZIG_ARGS=(-Dtarget=wasm32-emscripten -Dcpu=generic -Dstrip=true -Doptimize=ReleaseFast) ;;
esac
[ -z "$DEST_ARG" ] || DEST="$(realpath -m "$DEST_ARG")"

cd "$ROOT"
log "Submodule modules/ghostty"
git submodule update --init --depth 1 modules/ghostty
SRC="$ROOT/modules/ghostty"
[ -f "$SRC/build.zig" ] || die "modules/ghostty is not checked out"

# Checked before Zig is provisioned: an up-to-date archive needs neither Zig nor the network.
STAMP_FILE="$DEST/.stamp"
STAMP="$(git -C "$SRC" rev-parse HEAD) zig-$ZIG_VERSION ${ZIG_ARGS[*]} $(sha256sum "$SCRIPT" | cut -c1-16)"
if [ "$CLEAN" -eq 0 ] && [ -f "$STAMP_FILE" ] && [ "$(cat "$STAMP_FILE")" = "$STAMP" ] \
        && [ -f "$DEST/lib/$ARCHIVE_NAME" ] && [ -f "$DEST/include/ghostty/vt.h" ]; then
    log "libghostty-vt ($TARGET) already staged (skip)"
    exit 0
fi

# The runtime libraries and binutils, found before the (long) build rather than after it.
RT_PATHS=(); RT_LIBC_PATHS=()
if [ "${#RT_LIBS[@]}" -gt 0 ]; then
    NM="${BINUTILS}nm"; OBJCOPY="${BINUTILS}objcopy"; LD="${BINUTILS}ld"
    for tool in "$RT_CC" "$NM" "$OBJCOPY" "$LD"; do
        command -v "$tool" >/dev/null || die "$tool not found (needed for $TARGET: binutils/gcc for that target)"
    done
    for lib in "${RT_LIBS[@]}"; do
        path="$("$RT_CC" -print-file-name="$lib")"
        [ "$path" != "$lib" ] && [ -f "$path" ] || die "$RT_CC cannot find $lib (the $TARGET runtime the archive is checked against)"
        RT_PATHS+=("$(realpath "$path")")
        case " ${RT_LIBC[*]} " in *" $lib "*) RT_LIBC_PATHS+=("$(realpath "$path")") ;; esac
    done
else
    command -v "$NM" >/dev/null || die "$NM not found (needed for $TARGET: source emsdk_env.sh)"
fi

provision_zig
log "libghostty-vt ($TARGET), Zig $ZIG_VERSION"
PREFIX="$DEPS_DIR/ghostty-prefix-$TARGET"
CACHE="$DEPS_DIR/ghostty-cache-$TARGET"
PKGS="$DEPS_DIR/zig-pkg"
LOG="$DEPS_DIR/ghostty-$TARGET.log"
mkdir -p "$ZIG_GLOBAL_CACHE_DIR" "$PKGS"
rm -rf "$DEST" "$PREFIX"
[ "$CLEAN" -eq 1 ] && rm -rf "$CACHE"

# A network-fetch failure, as Zig reports it, not a compile error.
NET_ERR='error:.*(HTTP|ConnectionResetByPeer|ConnectionTimedOut|ConnectionRefused|NetworkUnreachable|TemporaryNameServerFailure|UnknownHostName|TlsInitializationFailed|UnexpectedConnectionFailure)'
ok=0
for try in $(seq 1 "$FETCH_TRIES"); do
    if (cd "$SRC" && "$ZIG" build -Demit-lib-vt "${ZIG_ARGS[@]}" \
            --prefix "$PREFIX" --cache-dir "$CACHE" --pkg-dir "$PKGS") > "$LOG" 2>&1; then
        ok=1; break
    fi
    if ! grep -qE "$NET_ERR" "$LOG"; then
        tail -40 "$LOG"; die "zig build failed (full log: $LOG)"
    fi
    echo "zig build: network error fetching dependencies (attempt $try of $FETCH_TRIES):" >&2
    grep -E "$NET_ERR" "$LOG" | head -3 >&2
    if [ "$try" -lt "$FETCH_TRIES" ]; then sleep $((try * 10)); fi
done
[ "$ok" -eq 1 ] || { tail -20 "$LOG"; die "zig build still failing on network errors after $FETCH_TRIES attempts (full log: $LOG)"; }

[ -f "$PREFIX/lib/$ARCHIVE_NAME" ] || { ls -R "$PREFIX" >&2; die "zig build did not produce lib/$ARCHIVE_NAME"; }

# --- Post-process the archive -------------------------------------------------
# Members are named by their absolute path in the build cache; repack them under their
# base names. Zig's compiler_rt member is not shipped as is: it holds weak definitions of
# memcpy, memset, strlen, __stack_chk_fail, ... that the linker would bind the ENGINE's own
# calls to (bypassing libc, and the sanitizers' interceptors). The 128-bit integer and
# soft-float helpers it also provides come from the target's runtime; any the runtime lacks
# are kept from compiler_rt with every other global symbol localized (#708). Since #716 no
# target lacks one, so nothing is kept; the step stays for a future Ghostty that needs one.
export LC_ALL=C   # sort/comm
STAGE="$DEPS_DIR/ghostty-repack-$TARGET"
rm -rf "$STAGE"; mkdir -p "$STAGE/x" "$STAGE/rt"
members="$("$ZIG" ar t "$PREFIX/lib/$ARCHIVE_NAME")"
dups="$(echo "$members" | sed 's#.*/##' | sort | uniq -d)"
[ -z "$dups" ] || die "archive has members with the same base name: $dups"
(cd "$STAGE/x" && "$ZIG" ar x "$PREFIX/lib/$ARCHIVE_NAME")
shopt -s nullglob
rt_objs=("$STAGE"/x/compiler_rt.*)
shopt -u nullglob
[ "${#rt_objs[@]}" -le 1 ] || die "more than one compiler_rt member: ${rt_objs[*]}"
RT_OBJ=""
if [ "${#rt_objs[@]}" -eq 1 ]; then RT_OBJ="$STAGE/rt/$(basename "${rt_objs[0]}")"; mv "${rt_objs[0]}" "$RT_OBJ"; fi
[ -z "$(ls "$STAGE/x" | grep -i 'compiler_rt' || true)" ] || die "compiler_rt member not removed"

# Global symbols defined / left undefined (weak undefined ones need no definition).
sym_defined() {
    "$NM" --quiet --defined-only "$@" | awk 'NF==3 && ($2 ~ /^[A-Z]$/ || $2=="i") {sub(/@.*/,"",$3); print $3}' | sort -u
}
sym_undefined() {
    "$NM" --quiet "$@" | awk 'NF==2 && $1=="U" {sub(/@.*/,"",$2); print $2}' | sort -u
}
lib_syms() {
    for lib in "$@"; do
        case "$lib" in
            *.so|*.so.*) "$NM" -D --defined-only "$lib" | awk 'NF==3 {sub(/@.*/,"",$3); print $3}' ;;
            *) sym_defined "$lib" ;;
        esac
    done | sort -u
}
HELPERS="compiler_rt_helpers.o"
if [ "${#RT_PATHS[@]}" -gt 0 ]; then
    lib_syms "${RT_PATHS[@]}" > "$STAGE/runtime.syms"
    lib_syms "${RT_LIBC_PATHS[@]}" > "$STAGE/libc.syms"
    [ -s "$STAGE/runtime.syms" ] && [ -s "$STAGE/libc.syms" ] || die "no symbols read from ${RT_PATHS[*]}"
    # Zig also emits weak libc functions outside compiler_rt (aarch64: memset in the main
    # object). Made local, they serve only the object's own calls.
    for o in "$STAGE"/x/*; do
        "$NM" --quiet --defined-only "$o" | awk 'NF==3 && ($2=="W" || $2=="V") {print $3}' | sort -u \
            | comm -12 - "$STAGE/libc.syms" > "$STAGE/weak-libc.syms"
        if [ -s "$STAGE/weak-libc.syms" ]; then
            echo "$(basename "$o"): weak $(tr '\n' ' ' < "$STAGE/weak-libc.syms")-- made local"
            "$OBJCOPY" $(sed 's/^/--localize-symbol=/' "$STAGE/weak-libc.syms") "$o"
        fi
    done
    sym_defined "$STAGE"/x/* | sort -u - "$STAGE/runtime.syms" > "$STAGE/provided.syms"
    sym_undefined "$STAGE"/x/* | comm -23 - "$STAGE/provided.syms" > "$STAGE/missing.syms"
    if [ -s "$STAGE/missing.syms" ] && [ -n "$RT_OBJ" ]; then
        sym_defined "$RT_OBJ" | comm -12 "$STAGE/missing.syms" - > "$STAGE/keep.syms"
        if [ -s "$STAGE/keep.syms" ]; then
            echo "runtime lacks $(tr '\n' ' ' < "$STAGE/keep.syms")-- kept from compiler_rt as $HELPERS"
            # Only the sections those helpers reach (a relocatable link rooted at them), then
            # every global but them made local.
            "$LD" -r --gc-sections $(sed 's/^/-u /' "$STAGE/keep.syms") "$RT_OBJ" -o "$STAGE/rt/helpers.o"
            "$OBJCOPY" $(sed 's/^/--keep-global-symbol=/' "$STAGE/keep.syms") "$STAGE/rt/helpers.o" "$STAGE/x/$HELPERS"
        fi
    fi
fi

# The C++ members carry the build host's absolute paths (symbol tables); dropping local
# symbols leaves everything the linker needs. (wasm objects: no tool here, none needed.)
if [ "${#RT_PATHS[@]}" -gt 0 ]; then
    for o in "$STAGE"/x/*; do "$OBJCOPY" --strip-unneeded "$o"; done
fi
(cd "$STAGE/x" && "$ZIG" ar crs "$STAGE/$ARCHIVE_NAME" *)

# --- Link gate (#708, #716) ----------------------------------------------------
# Every target: the archive defines no sanitizer runtime entry point. A weak
# __ubsan_handle_* (Zig's bundled UBSan runtime) answers the engine's own -fsanitize checks
# in place of libubsan's, so UBSAN_OPTIONS is ignored and reports end in a Zig panic.
sanitizer_defs="$(sym_defined "$STAGE/$ARCHIVE_NAME" | grep -E '^__(ubsan|asan|tsan|msan|lsan|hwasan|dfsan|sanitizer)_' || true)"
[ -z "$sanitizer_defs" ] || die "libghostty-vt ($TARGET) defines sanitizer runtime entry points the engine's sanitizer calls would bind to (#716): $(echo $sanitizer_defs)"
if [ "$TARGET" = wasm ]; then
    if sym_undefined "$STAGE/$ARCHIVE_NAME" | grep -qx '__extendxftf2'; then
        die "libghostty-vt (wasm) references __extendxftf2, which emscripten's compiler-rt does not define (#716)"
    fi
    echo "link gate: no sanitizer entry points, no __extendxftf2 (wasm)"
fi
# Native and windows: everything the repacked archive leaves undefined must be defined by
# the target's runtime libraries; the archive exports no C library function (no memcpy &
# co.); and the kept helpers, if any, export nothing but themselves.
if [ "${#RT_PATHS[@]}" -gt 0 ]; then
    libc_defs="$(sym_defined "$STAGE/$ARCHIVE_NAME" | comm -12 - "$STAGE/libc.syms")"
    [ -z "$libc_defs" ] || die "libghostty-vt ($TARGET) exports C library functions the engine's calls would bind to: $(echo $libc_defs)"
    sym_defined "$STAGE/$ARCHIVE_NAME" | sort -u - "$STAGE/runtime.syms" > "$STAGE/provided.syms"
    sym_undefined "$STAGE/$ARCHIVE_NAME" | comm -23 - "$STAGE/provided.syms" > "$STAGE/unresolved.syms"
    if [ -s "$STAGE/unresolved.syms" ]; then
        die "libghostty-vt ($TARGET) would not link: these symbols are undefined in the archive and not defined by the runtime ($(printf '%s ' "${RT_PATHS[@]}")):
$(sed 's/^/    /' "$STAGE/unresolved.syms")"
    fi
    if [ -f "$STAGE/x/$HELPERS" ]; then
        exported="$(sym_defined "$STAGE/x/$HELPERS")"
        [ "$exported" = "$(cat "$STAGE/keep.syms")" ] \
            || die "$HELPERS exports more than the missing helpers: $(echo $exported)"
        # Not even a local copy of anything the runtime defines (memcpy & co.; what
        # tests/unit/libghostty_vt_linked_test.py checks in the engine binary).
        shadow="$("$NM" --quiet --defined-only "$STAGE/x/$HELPERS" | awk 'NF==3 {print $3}' | sort -u | comm -12 - "$STAGE/runtime.syms")"
        [ -z "$shadow" ] || die "$HELPERS defines runtime functions: $(echo $shadow)"
    fi
    echo "link gate: no sanitizer entry points; every undefined symbol resolves against the $TARGET runtime"
fi

mkdir -p "$DEST/lib" "$DEST/include"
cp "$STAGE/$ARCHIVE_NAME" "$DEST/lib/"
cp -a "$PREFIX/include/ghostty" "$DEST/include/"
[ -f "$DEST/include/ghostty/vt.h" ] || die "headers not staged: include/ghostty/vt.h missing"
rm -rf "$STAGE"
echo "$STAMP" > "$STAMP_FILE"
echo "libghostty-vt staged in $DEST ($(du -h "$DEST/lib/$ARCHIVE_NAME" | cut -f1))"
