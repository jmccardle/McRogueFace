#!/usr/bin/env bash
#
# Build the embedded CPython from modules/cpython and stage it for linking.
#
# Usage:
#   tools/build_python.sh                    # default (GIL) build  -> __lib/
#   tools/build_python.sh --free-threaded    # PEP 703 build (3.Xt) -> __lib_ft/
#   tools/build_python.sh --debug            # pydebug (3.Xd) -> __lib_debug/  (make debug/asan/fuzz)
#   tools/build_python.sh --tsan             # free-threaded pydebug + ThreadSanitizer
#                                            #   (3.Xtd) -> __lib_tsan/        (make tsan)
#   tools/build_python.sh --clean ...        # wipe the out-of-tree build dir first
#   tools/build_python.sh --check-modules DIR
#                                            # only check that DIR (a pybuilddir, or a
#                                            #   staged lib.linux-<machine>-3.X) holds every
#                                            #   module in cpython_required_modules.tsv
#   tools/build_python.sh --check-openssl DIR
#                                            # only check that no module in DIR needs an
#                                            #   OpenSSL symbol version above the floor's
#
# _ssl and _hashlib are always built against the Linux package floor's OpenSSL
# headers (Ubuntu 24.04's, OPENSSL_FLOOR below, laid out by
# tools/fetch_floor_openssl.sh), whatever OpenSSL the build host has, so that the
# package loads on every supported distro without shipping OpenSSL. The build fails
# if a module still records a newer OPENSSL_x.y.z symbol version.
#
# Environment:
#   MCRF_SYSROOT   Optional prefix holding extra -dev headers/libs (e.g. extracted
#                  with `apt-get download` + `dpkg -x` on a machine without root).
#                  Used for libzstd (_zstd) and libuuid (_uuid).
#
# Output layout (what CMakeLists.txt and McRFPy_API.cpp expect):
#   <out>/libpython3.X[t].so{,.1.0}
#   <out>/Python/Lib/                         pure-Python stdlib
#   <out>/Python/lib.linux-<machine>-3.X/     extension modules + _sysconfigdata
#                                             (<machine>: uname -m, as CPython names it)
#
# The variant builds stage to their own dir and are overlaid on top of __lib/
# by CMake (MCRF_FREE_THREADED_PYTHON / MCRF_DEBUG_PYTHON). Extension module
# filenames carry the ABI tag (cpython-315, -315t, -315d, -315td), so they can
# share one lib.linux-<machine>-3.X dir with the default build's modules.
#
# Note (3.15+): configure no longer falls back to the bundled libmpdec, and
# without it `decimal` silently degrades to _pydecimal. We pass
# --without-system-libmpdec so _decimal is self-contained in the bundle.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
CPYTHON_DIR="$PROJECT_ROOT/modules/cpython"
JOBS="$(nproc 2>/dev/null || echo 4)"
# The Linux package floor's OpenSSL (Ubuntu 24.04). Pinned with its headers in
# tools/fetch_floor_openssl.sh; a module may need no OPENSSL_x.y.z above this.
OPENSSL_FLOOR=3.0.13

VARIANT=default
VARIANT_FLAG=""
CLEAN=0
CHECK_DIR=""
CHECK_OPENSSL_DIR=""
while [ $# -gt 0 ]; do
    case "$1" in
        --free-threaded) VARIANT=ft; VARIANT_FLAG=" --free-threaded" ;;
        --debug) VARIANT=debug; VARIANT_FLAG=" --debug" ;;
        --tsan) VARIANT=tsan; VARIANT_FLAG=" --tsan" ;;
        --clean) CLEAN=1 ;;
        --check-modules)
            [ $# -ge 2 ] || { echo "ERROR: --check-modules needs a directory" >&2; exit 1; }
            CHECK_DIR="$2"; shift ;;
        --check-openssl)
            [ $# -ge 2 ] || { echo "ERROR: --check-openssl needs a directory" >&2; exit 1; }
            CHECK_OPENSSL_DIR="$2"; shift ;;
        --help|-h)
            sed -n '2,44p' "$0"
            exit 0
            ;;
        *)
            echo "Unknown argument: $1"
            exit 1
            ;;
    esac
    shift
done

# Fail early: CPython builds without any optional module whose -dev package is missing
# and only prints a notice. Everything the package promises must exist (#707).
# check_required_modules EXT_DIR [MAKE_LOG]: exit 1 naming each missing module.
check_required_modules() {
    local ext_dir="$1" make_log="${2:-}"
    local required_tsv="$SCRIPT_DIR/cpython_required_modules.tsv"
    [ -f "$required_tsv" ] || { echo "ERROR: $required_tsv not found" >&2; exit 1; }
    [ -d "$ext_dir" ] || { echo "ERROR: $ext_dir is not a directory" >&2; exit 1; }
    local mod devpkg _runtime missing_report="" missing_pkgs=""
    while IFS=$'\t' read -r mod devpkg _runtime; do
        case "$mod" in ''|'#'*) continue ;; esac
        if ! compgen -G "$ext_dir/$mod.cpython-*.so" > /dev/null; then
            missing_report+="  $mod  (needs $devpkg)"$'\n'
            case " $missing_pkgs " in *" $devpkg "*) ;; *) missing_pkgs+="$devpkg " ;; esac
        fi
    done < "$required_tsv"
    if [ -n "$missing_report" ]; then
        {
            echo "ERROR: CPython was built without extension modules McRogueFace requires:"
            printf '%s' "$missing_report"
            echo "Install the -dev packages:"
            echo "  sudo apt install $missing_pkgs"
            echo "then rebuild CPython from scratch:"
            echo "  tools/build_python.sh --clean$VARIANT_FLAG"
            echo "No root: tools/fetch_dev_headers.sh, export MCRF_SYSROOT=<its dir>, then the same --clean."
            echo "(configure only runs when there is no Makefile, so without --clean a rebuild"
            echo "after installing the packages reports the same modules.)"
            if [ -n "$make_log" ]; then echo "CPython's own report is in $make_log"; fi
        } >&2
        exit 1
    fi
}

# check_openssl_floor EXT_DIR: exit 1 if any module in EXT_DIR records an OpenSSL symbol
# version newer than OPENSSL_FLOOR (it would not load on the floor distro), or if none
# records any (the check would be checking nothing: _ssl/_hashlib not linked, or
# readelf's format changed).
check_openssl_floor() {
    local ext_dir="$1" so needs v bad="" seen=0
    [ -d "$ext_dir" ] || { echo "ERROR: $ext_dir is not a directory" >&2; exit 1; }
    command -v readelf >/dev/null || { echo "ERROR: readelf not found (binutils)" >&2; exit 1; }
    for so in "$ext_dir"/*.so; do
        [ -e "$so" ] || continue
        needs="$(readelf -V --wide "$so")" || { echo "ERROR: readelf failed on $so" >&2; exit 1; }
        for v in $(printf '%s\n' "$needs" | sed -n 's/.*Name: OPENSSL_\([0-9][0-9.]*\) .*/\1/p' | sort -u); do
            seen=1
            if [ "$(printf '%s\n%s\n' "$v" "$OPENSSL_FLOOR" | sort -V | tail -1)" != "$OPENSSL_FLOOR" ]; then
                bad+="  $(basename "$so") needs OPENSSL_$v"$'\n'
            fi
        done
    done
    if [ "$seen" -eq 0 ]; then
        echo "ERROR: no module in $ext_dir needs any OPENSSL_x.y.z symbol version; _ssl/_hashlib are not linked against OpenSSL 3" >&2
        exit 1
    fi
    if [ -n "$bad" ]; then
        {
            echo "ERROR: CPython modules need a newer OpenSSL than the package floor's ($OPENSSL_FLOOR, Ubuntu 24.04):"
            printf '%s' "$bad"
            echo "They were compiled against newer OpenSSL headers. tools/build_python.sh builds against"
            echo "the floor's (tools/fetch_floor_openssl.sh); rebuild with: tools/build_python.sh --clean$VARIANT_FLAG"
        } >&2
        exit 1
    fi
}

if [ -n "$CHECK_DIR" ]; then
    check_required_modules "$CHECK_DIR"
    echo "All required CPython extension modules present in $CHECK_DIR"
    exit 0
fi
if [ -n "$CHECK_OPENSSL_DIR" ]; then
    check_openssl_floor "$CHECK_OPENSSL_DIR"
    echo "No module in $CHECK_OPENSSL_DIR needs an OpenSSL newer than $OPENSSL_FLOOR"
    exit 0
fi

if [ ! -f "$CPYTHON_DIR/configure" ]; then
    echo "ERROR: $CPYTHON_DIR/configure not found - initialize the cpython submodule"
    exit 1
fi

# Include/Python.h does #include "pyconfig.h", which searches Include/ before
# the build dir: a stray in-tree copy (older tooling put one there) silently
# replaces this build's configure results -- or breaks cross builds outright.
for stray in "$CPYTHON_DIR/Include/pyconfig.h" "$CPYTHON_DIR/pyconfig.h"; do
    if [ -e "$stray" ]; then
        echo "ERROR: $stray exists and would shadow the build's own pyconfig.h."
        echo "       Remove it (the staged copy lives in <lib dir>/include/pyconfig.h)."
        exit 1
    fi
done

# Derive "3.15" from Include/patchlevel.h so nothing here is version-pinned
PY_VER="$(sed -n 's/^#define PY_VERSION[[:space:]]*"\([0-9]*\.[0-9]*\).*/\1/p' "$CPYTHON_DIR/Include/patchlevel.h")"
PY_VER_FULL="$(sed -n 's/^#define PY_VERSION[[:space:]]*"\(.*\)"/\1/p' "$CPYTHON_DIR/Include/patchlevel.h")"
PY_NODOT="${PY_VER/./}"

case "$VARIANT" in
    default) ABI_T="";   OUT_DIR="$PROJECT_ROOT/__lib";       EXTRA_CONFIGURE=() ;;
    ft)      ABI_T="t";  OUT_DIR="$PROJECT_ROOT/__lib_ft";    EXTRA_CONFIGURE=(--disable-gil) ;;
    debug)   ABI_T="d";  OUT_DIR="$PROJECT_ROOT/__lib_debug"; EXTRA_CONFIGURE=(--with-pydebug) ;;
    tsan)    ABI_T="td"; OUT_DIR="$PROJECT_ROOT/__lib_tsan"
             EXTRA_CONFIGURE=(--with-pydebug --disable-gil --with-thread-sanitizer) ;;
esac
BUILD_DIR="$PROJECT_ROOT/build-cpython${PY_NODOT}${ABI_T}"
if [ "$VARIANT" = tsan ]; then BUILD_DIR="${BUILD_DIR}-tsan"; fi

echo "=== CPython $PY_VER_FULL ($VARIANT, abiflags '${ABI_T}') -> $OUT_DIR ==="

if [ "$CLEAN" -eq 1 ]; then
    rm -rf "$BUILD_DIR"
fi
mkdir -p "$BUILD_DIR"
cd "$BUILD_DIR"

if [ -n "${MCRF_SYSROOT:-}" ]; then
    MULTIARCH="$(gcc -print-multiarch)"
    [ -n "$MULTIARCH" ] || { echo "ERROR: gcc -print-multiarch is empty; MCRF_SYSROOT needs a Debian-style multiarch gcc" >&2; exit 1; }
    SYSLIB="$MCRF_SYSROOT/usr/lib/$MULTIARCH"
    export LIBZSTD_CFLAGS="-I$MCRF_SYSROOT/usr/include"
    export LIBZSTD_LIBS="-L$SYSLIB -lzstd"
    export LIBUUID_CFLAGS="-I$MCRF_SYSROOT/usr/include/uuid"
    export LIBUUID_LIBS="-L$SYSLIB -luuid"
    # Every other optional module (#713). Most are found through pkg-config (openssl, ffi,
    # lzma, bz2, zlib, readline, ncurses/panel): LIBDIR, not PATH, so a stale system .pc
    # can't win over the sysroot's, and SYSROOT_DIR turns the .pc files' prefix=/usr into
    # the sysroot. gdbm and sqlite3 ship no usable .pc: configure probes them with plain
    # header/library checks, which read CPPFLAGS/LDFLAGS. Debian puts openssl/ffi headers
    # in the multiarch include dir.
    export PKG_CONFIG_LIBDIR="$SYSLIB/pkgconfig:$MCRF_SYSROOT/usr/share/pkgconfig"
    export PKG_CONFIG_SYSROOT_DIR="$MCRF_SYSROOT"
    export CPPFLAGS="-I$MCRF_SYSROOT/usr/include -I$MCRF_SYSROOT/usr/include/$MULTIARCH ${CPPFLAGS:-}"
    export LDFLAGS="-L$SYSLIB ${LDFLAGS:-}"
fi

# The floor's OpenSSL headers (see the top of this file). --with-openssl puts them first
# on _ssl/_hashlib's command lines, ahead of the host's and MCRF_SYSROOT's.
OPENSSL_DIR="$("$SCRIPT_DIR/fetch_floor_openssl.sh" | tail -1)"
got="$(sed -n 's/^# *define OPENSSL_VERSION_STR "\(.*\)"/\1/p' "$OPENSSL_DIR/include/openssl/opensslv.h")"
[ "$got" = "$OPENSSL_FLOOR" ] || {
    echo "ERROR: $OPENSSL_DIR holds OpenSSL '$got' but OPENSSL_FLOOR is $OPENSSL_FLOOR; update both pins together" >&2
    exit 1
}

CONFIGURE_ARGS=(
    --enable-shared
    --without-system-libmpdec
    --with-openssl="$OPENSSL_DIR"
    "${EXTRA_CONFIGURE[@]}"
)
# configure only runs when there is no Makefile; a build dir configured with other
# arguments (e.g. before the floor OpenSSL) is reconfigured rather than reused.
WANT_ARGS="$(printf '%s\n' "${CONFIGURE_ARGS[@]}")"
if [ -f Makefile ] && [ "$(cat configure.args 2>/dev/null)" != "$WANT_ARGS" ]; then
    echo "configure arguments changed since $BUILD_DIR was configured; reconfiguring"
    rm -f Makefile configure.args
fi
if [ ! -f Makefile ]; then
    "$CPYTHON_DIR/configure" "${CONFIGURE_ARGS[@]}" > configure.log 2>&1 \
        || { tail -30 configure.log; exit 1; }
    printf '%s\n' "$WANT_ARGS" > configure.args
fi

# sys.version's git stamp: CPython runs `git --git-dir $(srcdir)/.git describe
# --dirty` from the build dir, which git then takes as the work tree -- every
# source file looks deleted, so a pristine checkout reports "v3.X.Y-dirty".
# Point git at the real work tree, and drop getbuildinfo.o so the stamp is
# recompiled for whatever the submodule is checked out at now.
rm -f Modules/getbuildinfo.o
GIT_WORK_TREE="$CPYTHON_DIR" make -j"$JOBS" > make.log 2>&1 || { tail -40 make.log; exit 1; }
grep -A4 "necessary bits" make.log || true

PYBUILDDIR="$BUILD_DIR/$(cat pybuilddir.txt)"
check_required_modules "$PYBUILDDIR" "$BUILD_DIR/make.log"
check_openssl_floor "$PYBUILDDIR"

# --- Stage ---
LIBNAME="libpython${PY_VER}${ABI_T}.so.1.0"
# CPython's own name for it (lib.linux-<machine>-3.X, every variant), not written down here.
EXT_DIRNAME="$(basename "$(cat pybuilddir.txt)")"
case "$EXT_DIRNAME" in
    lib.linux-*-"$PY_VER") ;;
    *) echo "ERROR: unexpected pybuilddir '$EXT_DIRNAME' (expected lib.linux-<machine>-$PY_VER)" >&2; exit 1 ;;
esac
DEST_EXT="$OUT_DIR/Python/$EXT_DIRNAME"

mkdir -p "$OUT_DIR" "$DEST_EXT"
# One interpreter per staging dir: the stdlib below is replaced wholesale, so
# a libpython / extension dir left over from a previous pin would be loadable
# against the wrong stdlib (and package.sh would pick it up by name).
for stale in "$OUT_DIR"/libpython3.*"${ABI_T}".so* "$OUT_DIR"/Python/lib.linux-*-3.*; do
    case "$stale" in
        "$OUT_DIR/libpython${PY_VER}${ABI_T}.so"*|"$DEST_EXT") ;;
        *) [ -e "$stale" ] && { echo "Removing stale $(basename "$stale")"; rm -rf "$stale"; } ;;
    esac
done
install -m 755 "$LIBNAME" "$OUT_DIR/$LIBNAME"
# --strip-debug, not --strip-unneeded: drop DWARF but keep .symtab, so perf/gdb
# name the interpreter's static functions instead of "??" (#421; ~+0.5 MB).
STRIP=1
case "$VARIANT" in debug|tsan) STRIP=0 ;; esac   # keep symbols for sanitizer/gdb traces
if [ "$STRIP" -eq 1 ]; then strip --strip-debug "$OUT_DIR/$LIBNAME"; fi
ln -sf "$LIBNAME" "$OUT_DIR/libpython${PY_VER}${ABI_T}.so"

# pyconfig.h is generated per build (the free-threaded one defines
# Py_GIL_DISABLED), so it lives with the lib rather than in deps/cpython.
mkdir -p "$OUT_DIR/include"
cp pyconfig.h "$OUT_DIR/include/pyconfig.h"

# Extension modules (skip CPython's own test-only modules)
# (pybuilddir entries are symlinks into Modules/, hence -L / cp -L)
find -L "$PYBUILDDIR" -maxdepth 1 -type f \( -name '*.so' -o -name '_sysconfig*' \) \
    ! -name '_test*' ! -name 'xxsubtype*' ! -name 'xxlimited*' ! -name '_ctypes_test*' \
    -exec cp -L {} "$DEST_EXT/" \;
if [ "$STRIP" -eq 1 ]; then strip --strip-debug "$DEST_EXT"/*.so; fi

# Pure-Python stdlib (shared by both builds; tests excluded to save ~40 MB)
rsync -a --delete --exclude '__pycache__' --exclude 'test/' \
    "$CPYTHON_DIR/Lib/" "$OUT_DIR/Python/Lib/"

echo "Staged $(ls "$DEST_EXT" | wc -l) extension modules and $LIBNAME into $OUT_DIR"
