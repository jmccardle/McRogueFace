#!/usr/bin/env bash
#
# Lay out the Linux package floor's OpenSSL headers as an OpenSSL prefix, for
# tools/build_python.sh to build _ssl and _hashlib against.
#
# Usage:
#   tools/fetch_floor_openssl.sh [DIR]      # default: build-openssl-floor/
#   (prints DIR on its last line; a second run with the same pin does nothing)
#
# Why: the package does not ship OpenSSL; it uses the host's libssl3. The oldest
# host it supports (README.md: Debian 13 / Ubuntu 24.04) is Ubuntu 24.04, OpenSSL
# 3.0.13. Built against a newer OpenSSL's headers, _ssl/_hashlib reference newer
# functions (symbol versions OPENSSL_3.2.0 ... ) and fail to load there. OpenSSL 3
# keeps its ABI backward compatible, so modules built against 3.0's headers load
# on 3.0 and on every later 3.x.
#
# DIR/include/openssl/  Ubuntu 24.04's libssl-dev headers (the multiarch
#                       configuration.h / opensslconf.h merged in)
# DIR/lib/libssl.so, libcrypto.so -> the host's libssl.so.3 / libcrypto.so.3
#   Linking against the host's newer library is right: a module records the symbol
#   version of each function it calls, and the 3.0 headers only declare 3.0's.
#   build_python.sh checks the result (--check-openssl).
#
# The package is Ubuntu noble's release-pocket libssl-dev, which stays in the archive
# for the life of the release; its SHA256 is pinned per architecture (from noble's
# Packages index). Changing the floor: update FLOOR_* here and OPENSSL_FLOOR in
# build_python.sh together (build_python.sh fails when they disagree).

set -euo pipefail

FLOOR_VERSION=3.0.13
FLOOR_DEB_VERSION=3.0.13-0ubuntu3

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
DIR="$(realpath -m "${1:-$PROJECT_ROOT/build-openssl-floor}")"

case "$(uname -m)" in
    x86_64)  ARCH=amd64; MULTIARCH=x86_64-linux-gnu
             MIRROR=http://archive.ubuntu.com/ubuntu
             SHA256=7135fe0e6a78b15fe4e30660765b67887ae33b36a7902293c2d7fddc09e13397 ;;
    aarch64) ARCH=arm64; MULTIARCH=aarch64-linux-gnu
             MIRROR=http://ports.ubuntu.com/ubuntu-ports
             SHA256=6de1d5fba4be658601fa100af502d968158409e2b256fd12cbc18e093bc69240 ;;
    *) echo "ERROR: no pinned floor OpenSSL for $(uname -m) (only x86_64, aarch64)" >&2; exit 1 ;;
esac
DEB="libssl-dev_${FLOOR_DEB_VERSION}_${ARCH}.deb"
STAMP="$DEB $SHA256"

if [ -f "$DIR/.stamp" ] && [ "$(cat "$DIR/.stamp")" = "$STAMP" ]; then
    echo "$DIR"
    exit 0
fi

# The host's runtime libraries the link resolves to (any distro: ask the compiler).
host_lib() {
    local p
    p="$(gcc -print-file-name="$1")"
    [ "$p" != "$1" ] && [ -e "$p" ] || {
        echo "ERROR: $1 not found by the compiler; install the host's OpenSSL 3 runtime (Debian: libssl3t64)" >&2
        exit 1
    }
    realpath -s "$p"
}
LIBSSL="$(host_lib libssl.so.3)"
LIBCRYPTO="$(host_lib libcrypto.so.3)"

command -v dpkg-deb >/dev/null || { echo "ERROR: dpkg-deb not found (needed to unpack $DEB)" >&2; exit 1; }

rm -rf "$DIR"
mkdir -p "$DIR/download" "$DIR/include" "$DIR/lib"
echo "Fetching $DEB (Ubuntu 24.04's OpenSSL $FLOOR_VERSION headers) ..." >&2
curl -fsSL --retry 3 -o "$DIR/download/$DEB" "$MIRROR/pool/main/o/openssl/$DEB"
echo "$SHA256  $DIR/download/$DEB" | sha256sum -c --quiet - >&2 \
    || { echo "ERROR: $DEB does not match its pinned SHA256" >&2; exit 1; }
dpkg-deb -x "$DIR/download/$DEB" "$DIR/download/root"

cp -a "$DIR/download/root/usr/include/openssl" "$DIR/include/"
cp -a "$DIR/download/root/usr/include/$MULTIARCH/openssl/." "$DIR/include/openssl/"
got="$(sed -n 's/^# *define OPENSSL_VERSION_STR "\(.*\)"/\1/p' "$DIR/include/openssl/opensslv.h")"
[ "$got" = "$FLOOR_VERSION" ] || { echo "ERROR: $DEB holds OpenSSL '$got', expected $FLOOR_VERSION" >&2; exit 1; }
ln -s "$LIBSSL" "$DIR/lib/libssl.so"
ln -s "$LIBCRYPTO" "$DIR/lib/libcrypto.so"
rm -rf "$DIR/download/root"

echo "$STAMP" > "$DIR/.stamp"
echo "$DIR"
