#!/usr/bin/env bash
#
# Unpack the -dev packages McRogueFace's dependencies need into a local prefix,
# for machines where you can't `sudo apt install` them (Debian/Ubuntu only).
#
# Usage:
#   tools/fetch_dev_headers.sh [SYSROOT]     # default: build-sysroot/
#   export MCRF_SYSROOT=$PWD/build-sysroot  # then: make deps && make
#
# -dev packages are only headers plus unversioned .so symlinks; the runtime
# libraries they point at must already be installed (they normally are on any
# desktop/X11 machine). The symlinks are re-pointed at /usr/lib/<multiarch>.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
SYSROOT="$(realpath -m "${1:-$PROJECT_ROOT/build-sysroot}")"
MULTIARCH="$(gcc -print-multiarch)"
[ -n "$MULTIARCH" ] || { echo "ERROR: gcc -print-multiarch is empty; the -dev sysroot needs a Debian-style multiarch gcc" >&2; exit 1; }

PACKAGES=(
    # X11 and GL (SDL3's drivers; the engine's display probe links libX11)
    libx11-dev libxrandr-dev libxcursor-dev libxrender-dev libxext-dev libxfixes-dev
    libxi-dev x11proto-dev libxcb1-dev libxau-dev libxdmcp-dev libudev-dev
    libgl-dev libglx-dev libopengl-dev libegl-dev
    # FreeType (the engine's text)
    libfreetype-dev libpng-dev libbrotli-dev
    # SDL3 (#731): it loads its window-system and audio libraries with dlopen, so a header
    # missing at build time silently drops a driver (tools/build_deps.sh asserts the set).
    libxss-dev libxinerama-dev libxkbcommon-dev libxtst-dev
    libwayland-dev wayland-protocols libdecor-0-dev libdbus-1-dev
    libasound2-dev libpulse-dev libpipewire-0.3-dev libspa-0.2-dev
)
# CPython optional modules: the dev-package column of the list build_python.sh enforces
while IFS=$'\t' read -r mod devpkg _runtime; do
    case "$mod" in ''|'#'*) continue ;; esac
    case " ${PACKAGES[*]} " in *" $devpkg "*) ;; *) PACKAGES+=("$devpkg") ;; esac
done < "$SCRIPT_DIR/cpython_required_modules.tsv"

command -v apt-get >/dev/null || { echo "ERROR: apt-get not found (Debian/Ubuntu only)"; exit 1; }

mkdir -p "$SYSROOT/debs"
cd "$SYSROOT/debs"
echo "Downloading ${#PACKAGES[@]} -dev packages into $SYSROOT/debs ..."
apt-get download "${PACKAGES[@]}" > download.log 2>&1 || { tail -20 download.log; exit 1; }
for f in *.deb; do dpkg -x "$f" "$SYSROOT"; done

LIBDIR="$SYSROOT/usr/lib/$MULTIARCH"
cd "$LIBDIR"
rm -f ./*.a
missing=0
for l in *.so; do
    t="$(readlink "$l" || true)"
    [ -z "$t" ] || [ -e "$t" ] && continue
    if [ -e "/usr/lib/$MULTIARCH/$t" ]; then
        ln -sf "/usr/lib/$MULTIARCH/$t" "$l"
    else
        echo "WARNING: runtime library for $l ($t) is not installed"
        missing=1
    fi
done

# pkg-config files name /usr: point them into the sysroot, so that what CMake's pkg-config
# finds through CMAKE_PREFIX_PATH (SDL3 asks it for Wayland, PipeWire, PulseAudio, ...) gives
# the sysroot's include directories, not the host's (which do not have these headers).
for pc in "$LIBDIR"/pkgconfig/*.pc "$SYSROOT"/usr/share/pkgconfig/*.pc; do
    [ -f "$pc" ] || continue
    sed -i -E "s#^([A-Za-z_]+)=/usr(/|\$)#\1=$SYSROOT/usr\2#" "$pc"
done

echo
echo "Dev headers unpacked to $SYSROOT"
echo "Use with:  export MCRF_SYSROOT=$SYSROOT"
[ "$missing" -eq 0 ] || echo "Some runtime libraries are missing (see warnings); their features may not build."
