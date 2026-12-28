#!/bin/bash
# Cut a McRogueFace release (#475):  make release VERSION=0.3.1 [NEXT_VERSION=0.3.2-dev]
# or a pre-release:                   make release VERSION=0.7.0-preview.1 [NEXT_VERSION=0.7.0-dev]
#
# The version header (src/McRogueFaceVersion.h) is the only source of truth: between
# releases master says "0.3.1-dev", the release commit says "0.3.1", and the tag is
# applied LAST, so a tag only ever marks a commit that passed everything below.
#
#   1. check   clean master, tag free, the tools each step needs are present, and the
#              site's cookbook fences equal their engine snippets (inject_snippets.py --check, #541)
#   2. bump    header -> VERSION, build
#   3. test    full suite (run_tests.py -j TEST_JOBS, default nproc-2) + check-snippets
#   4. docs    docs + manifest, stamp snippets (verified=VERSION), snippet shots
#   5. package Linux, Windows, WASM -- each unpacked, its default game booted, then probed
#              (tools/smoke_package.py, #704)
#   6. commit  "Release VERSION": header, manifest, snippet stamps
#   7. tag     VERSION
#   8. site    reference + library pinned to the tag (left uncommitted for review);
#              skipped for a pre-release: the public site stays on the last final release
#              then the playground (#813): `make playground` from the tag, its web tests,
#              `make deploy-playground` into SITE_DIR (uncommitted), and the DEPLOYED files
#              booted in a browser must report mcrfpy.__version__ == VERSION
#   9. bump    header -> NEXT_VERSION, commit
#
# A pre-release (x.y.z-<id>, e.g. 0.7.0-preview.1 or 0.7.0-rc.1; never -dev) is cut exactly
# as a release (suite, docs, packages smoke-tested, commit, tag) except step 8, and NEXT_VERSION
# defaults to x.y.z-dev: master goes back to the cycle it came from.
#
# The site and the playground are built at step 8, while the working tree is still the tag: after the
# bump the manifest says NEXT_VERSION.
#
# It never pushes and never publishes: those stay manual. A failure before step 7
# leaves an uncommitted, untagged tree; `git checkout .` resets it.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

VERSION="${1:-}"
NEXT_VERSION="${2:-}"
SITE_DIR="${SITE_DIR:-$ROOT/../mcrogueface.github.io}"
HEADER=src/McRogueFaceVersion.h
STEP="setup"
PRERELEASE=0

die() { echo "release: $*" >&2; exit 1; }
step() { STEP="$1"; echo; echo "=== [$STEP] $2 ==="; }
on_error() {
    echo >&2
    echo "release: FAILED in step '$STEP'." >&2
    if git rev-parse -q --verify "refs/tags/$VERSION" >/dev/null; then
        echo "  $VERSION is committed and tagged, and its packages are in dist/." >&2
        if [ "$PRERELEASE" = 1 ]; then
            echo "  Finish by hand: set the header to $NEXT_VERSION and commit \"Begin $NEXT_VERSION\"." >&2
        else
            echo "  Finish by hand from step '$STEP': rebuild the site pinned to $VERSION" >&2
            echo "  (tools/build_reference.py; tools/build_library.py --ref $VERSION --snippet-ref $VERSION)," >&2
            echo "  the playground (make playground; make test-wasm; make deploy-playground SITE_DIR=$SITE_DIR;" >&2
            echo "  the deployed $SITE_DIR/playground must boot reporting $VERSION: tests/wasm/run_wasm_tests.py --expect-version)," >&2
            echo "  then set the header to $NEXT_VERSION and commit \"Begin $NEXT_VERSION\"." >&2
        fi
    elif git log -1 --format=%s | grep -qx "Release $VERSION"; then
        echo "  'Release $VERSION' is committed but NOT tagged. Inspect it, then: git reset --hard HEAD~1" >&2
    else
        echo "  Nothing is committed or tagged. Reset with: git checkout ." >&2
    fi
}
trap on_error ERR

set_version() {
    sed -i "s|^#define MCRFPY_VERSION \".*\"$|#define MCRFPY_VERSION \"$1\"|" "$HEADER"
    [ "$(tools/version.sh)" = "$1" ] || die "could not set $HEADER to $1"
}

# A tracked-file view of the tree: submodules dirty themselves when built.
tracked_changes() { git status --porcelain --untracked-files=no | grep -v ' modules/' || true; }

USAGE="usage: make release VERSION=x.y.z or x.y.z-<pre-release id> (e.g. 0.7.0-preview.1, 0.7.0-rc.1) [NEXT_VERSION=x.y.z-dev]"
[[ "$VERSION" =~ ^([0-9]+)\.([0-9]+)\.([0-9]+)(-([0-9A-Za-z]+(\.[0-9A-Za-z]+)*))?$ ]] || die "$USAGE"
MAJ="${BASH_REMATCH[1]}" MIN="${BASH_REMATCH[2]}" PAT="${BASH_REMATCH[3]}" SUFFIX="${BASH_REMATCH[5]}"
CORE="$MAJ.$MIN.$PAT"
if [ -n "$SUFFIX" ]; then
    # -dev is what master says between releases, never a release of its own.
    [[ "$SUFFIX" != dev && "$SUFFIX" != dev.* ]] \
        || die "$VERSION is a development version, not a release; $USAGE"
    PRERELEASE=1
fi
if [ -z "$NEXT_VERSION" ]; then
    if [ "$PRERELEASE" = 1 ]; then
        NEXT_VERSION="$CORE-dev"     # back to the cycle the pre-release was cut from
    else
        NEXT_VERSION="$MAJ.$MIN.$((PAT + 1))-dev"
    fi
fi
[[ "$NEXT_VERSION" =~ ^[0-9]+\.[0-9]+\.[0-9]+-[0-9A-Za-z.]+$ ]] \
    || die "NEXT_VERSION ($NEXT_VERSION) must be a pre-release version such as 0.3.2-dev"

# --- 1. check ------------------------------------------------------------------------
step check "preflight for $VERSION (next: $NEXT_VERSION)"
CURRENT="$(tools/version.sh)"
[[ "$CURRENT" == *-dev ]] || die "the header says $CURRENT; master should say a -dev version between releases"
[ "$CURRENT" = "$CORE-dev" ] || echo "note: releasing $VERSION from $CURRENT"
[ "$(git rev-parse --abbrev-ref HEAD)" = master ] || die "not on master"
[ -z "$(tracked_changes)" ] || { tracked_changes >&2; die "tracked files have uncommitted changes"; }
# assets/ is the engine's shipped asset set (#717): tracked, and listed in
# cmake/engine_assets.txt. An untracked file there ships nowhere, but it is a sign of a tree
# that is not the one being released.
[ -z "$(git status --porcelain -- assets)" ] \
    || { git status --porcelain -- assets >&2; die "assets/ has untracked or changed files: track and list them (cmake/engine_assets.txt), or remove them"; }
! git rev-parse -q --verify "refs/tags/$VERSION" >/dev/null || die "tag $VERSION already exists"
# The previous FINAL release (a pre-release tag such as 0.7.0-preview.1 is never the base of
# the site's API delta).
BASE_REF="$(git describe --tags --abbrev=0 --exclude='*-*' 2>/dev/null)" || die "no previous release tag to measure the API delta from"
command -v emcmake >/dev/null || die "emcmake not found: source ~/emsdk/emsdk_env.sh"
command -v podman >/dev/null || command -v docker >/dev/null || die "podman or docker not found: they run the Linux package's clean-distro smoke test"
command -v wine >/dev/null || die "wine not found: it runs the Windows package's smoke test"
[ -x .venv-wasmtest/bin/python ] || die "Playwright venv missing: make test-wasm-setup"
if [ "$PRERELEASE" != 1 ]; then
    # #813: a final release also rebuilds and deploys the site's playground.
    [ -d "$SITE_DIR/playground" ] || die "$SITE_DIR/playground not found: the release deploys the playground there (#813)"
fi
if [ "$PRERELEASE" = 1 ]; then
    echo "note: $VERSION is a pre-release: the docs site is not rebuilt (it stays on $BASE_REF), so SITE_DIR is not checked"
else
    [ -d "$SITE_DIR" ] || die "SITE_DIR not found: $SITE_DIR"
    [ -z "$(git -C "$SITE_DIR" status --porcelain)" ] \
        || die "the site repo ($SITE_DIR) has uncommitted changes; the release rebuilds it, so commit or discard them first"
    # #541: every marked cookbook fence must equal the engine snippet it is injected from,
    # and no page may have grown ungated python fences. Drift fails the release here, before
    # a build, not after the tag.
    [ -f "$SITE_DIR/tools/inject_snippets.py" ] || die "$SITE_DIR has no tools/inject_snippets.py (#541); update the site checkout"
    python3 "$SITE_DIR/tools/inject_snippets.py" --check --engine "$ROOT" \
        || die "cookbook fences have drifted from tests/snippets (above): run tools/inject_snippets.py in $SITE_DIR and commit the site"
fi
# Everything that renders gets a private virtual display, never the caller's (including the
# commits: the pre-commit hook regenerates the docs, which loads the default texture): on a desktop
# an inherited DISPLAY put every test window on the user's screen (lag, and ~1.7 s per GL
# context, enough to time tests out). The suite itself runs -j workers, each on its own Xvfb.
command -v xvfb-run >/dev/null && command -v Xvfb >/dev/null \
    || die "rendering steps need Xvfb: install xvfb (xvfb-run)"
unset DISPLAY WAYLAND_DISPLAY
WITH_DISPLAY=(xvfb-run -a -s "-noreset")
TEST_JOBS="${TEST_JOBS:-$(( $(nproc) > 3 ? $(nproc) - 2 : 1 ))}"
echo "ok: master at $(git rev-parse --short HEAD), $CURRENT -> $VERSION, previous release $BASE_REF"

# --- 2. bump -------------------------------------------------------------------------
step bump "header -> $VERSION, build"
set_version "$VERSION"
make -j"$(nproc)"
# #531: compile the web target now. A desktop-only change broke it for a release cycle once;
# failing here is minutes in, not after the suite. package-web reuses this build.
make wasm-game

# --- 3. test -------------------------------------------------------------------------
step test "full suite and snippet check"
# -j > 1 starts its own Xvfb per worker; -j 1 needs the wrapper.
if [ "$TEST_JOBS" -gt 1 ]; then SUITE_DISPLAY=(); else SUITE_DISPLAY=("${WITH_DISPLAY[@]}"); fi
(cd tests && "${SUITE_DISPLAY[@]}" python3 run_tests.py -j "$TEST_JOBS")
"${WITH_DISPLAY[@]}" make check-snippets

# --- 4. docs -------------------------------------------------------------------------
step docs "docs, manifest, snippet stamps and shots"
"${WITH_DISPLAY[@]}" make docs
"${WITH_DISPLAY[@]}" make stamp-snippets
"${WITH_DISPLAY[@]}" make snippet-shots
[ "$(python3 -c 'import json; m = json.load(open("api/manifest.json")); print(m["version"], m["commit"])')" = "$VERSION None" ] \
    || die "api/manifest.json should say version $VERSION with commit null"

# --- 5. package ----------------------------------------------------------------------
step package "Linux, Windows and WASM packages, each smoke-tested"
rm -f -- dist/McRogueFace-"$VERSION"-*
make package-linux package-windows package-web
PACKAGES=(dist/McRogueFace-"$VERSION"-Linux.tar.gz
          dist/McRogueFace-"$VERSION"-Windows.zip
          dist/McRogueFace-"$VERSION"-WASM.zip)
"${WITH_DISPLAY[@]}" python3 tools/smoke_package.py --version "$VERSION" "${PACKAGES[@]}"

# --- 6. commit -----------------------------------------------------------------------
step commit "Release $VERSION"
git add "$HEADER" api/manifest.json tests/snippets
"${WITH_DISPLAY[@]}" git commit -q -m "Release $VERSION" -m "Packages built and smoke-tested by tools/release.sh (#475)."
[ -z "$(tracked_changes)" ] || { tracked_changes >&2; die "the release commit left tracked changes behind"; }

# --- 7. tag --------------------------------------------------------------------------
step tag "$VERSION"
git tag "$VERSION"

# --- 8. site -------------------------------------------------------------------------
if [ "$PRERELEASE" = 1 ]; then
    step site "skipped: $VERSION is a pre-release; the public docs site stays on $BASE_REF"
else
    step site "rebuild $SITE_DIR pinned to $VERSION"
    (cd "$SITE_DIR" && "${WITH_DISPLAY[@]}" python3 tools/build_reference.py)
    (cd "$SITE_DIR" && "${WITH_DISPLAY[@]}" python3 tools/build_library.py --ref "$VERSION" --snippet-ref "$VERSION")
    # The working tree is the tag here, so "." is $VERSION.
    python3 tools/api_delta.py "$BASE_REF" . --site-dir "$SITE_DIR" --format md

    # --- 8b. playground (#813) -------------------------------------------------------
    # The site's /playground/ is the engine's web REPL; it was last rebuilt by hand for
    # 0.4.0 while the site said 0.6.0. Built from the tag (the header says $VERSION), tested,
    # deployed uncommitted beside the rest of the site, then the deployed bytes are booted and
    # must report $VERSION (a stale build-playground/ or a failed copy fails here).
    step playground "build, test and deploy the playground into $SITE_DIR/playground"
    make playground
    make test-wasm
    make deploy-playground SITE_DIR="$SITE_DIR"
    .venv-wasmtest/bin/python tests/wasm/run_wasm_tests.py --build-dir "$SITE_DIR/playground" --expect-version "$VERSION"
fi

# --- 9. bump -------------------------------------------------------------------------
step next "header -> $NEXT_VERSION"
set_version "$NEXT_VERSION"
git add "$HEADER"
"${WITH_DISPLAY[@]}" git commit -q -m "Begin $NEXT_VERSION"

trap - ERR
echo
echo "=== Released $VERSION ==="
echo "Tag:      $VERSION ($(git rev-parse --short "$VERSION"))"
echo "Master:   $NEXT_VERSION ($(git rev-parse --short HEAD))"
echo "Packages: ${PACKAGES[*]}"
if [ "$PRERELEASE" = 1 ]; then
    echo "Site:     not rebuilt (pre-release; it stays on $BASE_REF)"
    echo "Next:     push master and the tag, then publish a GitHub pre-release with the packages."
else
    echo "Site:     $SITE_DIR (uncommitted, playground included, running $VERSION; review the API delta above, then commit)"
    echo "Next:     push master and the tag, then publish the GitHub release with the packages."
fi
