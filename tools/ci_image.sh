#!/usr/bin/env bash
# Build the playground's web image WITHOUT a docker daemon (CI runners have none) and push it.
#
#   tools/ci_image.sh build BUILD_DIR SHA [--dry-run]   push REGISTRY/REPO:<sha>
#   tools/ci_image.sh tag SHA SLUG                      move REGISTRY/REPO:<slug> to <sha>
#
# Two steps because the moving tag must move only after the commit's test results are
# published: the platform follows it, and imports those results by the image's revision.

# The image is the pinned nginx-unprivileged base plus ONE layer: the web build at
# /usr/share/nginx/html/, owned by 101:101 (the base's nginx user), index.html at the docroot
# (the build's own entry point is mcrogueface.html).
# --dry-run builds the layer tar only and prints its listing (no crane, no network).
# Env: REGISTRY_USER, REGISTRY_TOKEN (push); CRANE (default: crane); IMAGE_REGISTRY, IMAGE_REPO.
set -euo pipefail

mode=${1:?build|tag}
registry=${IMAGE_REGISTRY:-forge.goblincorps.com}
repo=${IMAGE_REPO:-ffwf-iac/mcrogueface-web}
crane=${CRANE:-crane}
# Pinned by digest, as the platform specifies: a moved tag cannot change what we ship.
# -alpine-slim, not -alpine: the site is static files, so nginx's xslt/curl/c-ares/libxml2
# packages (the full variant's CVE surface) have no business in it. Re-pin when the scanner
# flags the base: `podman pull` the tag, read the index digest from RepoDigests.
base='docker.io/nginxinc/nginx-unprivileged:1.30-alpine-slim@sha256:5d8bb9437d74a600ec5dbf90c035451c724dc33eac8d3a71078f6f8612c345f6'

login() {
    : "${REGISTRY_USER:?}" "${REGISTRY_TOKEN:?}"
    printf '%s' "$REGISTRY_TOKEN" | "$crane" auth login "$registry" -u "$REGISTRY_USER" --password-stdin
}
ref="$registry/$repo"

if [ "$mode" = tag ]; then
    sha=${2:?commit sha}; slug=${3:?tag slug}
    login
    "$crane" tag "$ref:$sha" "$slug"
    echo "tagged $ref:$slug -> $("$crane" digest "$ref:$sha")"
    exit 0
fi
[ "$mode" = build ] || { echo "usage: ci_image.sh build BUILD_DIR SHA [--dry-run] | tag SHA SLUG" >&2; exit 2; }
build_dir=${2:?build dir}; sha=${3:?commit sha}; dry=${4:-}

for f in mcrogueface.html mcrogueface.js mcrogueface.wasm mcrogueface.data; do
    [ -f "$build_dir/$f" ] || { echo "ci_image: $build_dir/$f missing; build the playground first" >&2; exit 1; }
done

work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
docroot="$work/stage/usr/share/nginx/html"
mkdir -p "$docroot"
cp "$build_dir"/mcrogueface.{js,wasm,data} "$docroot/"
cp "$build_dir/mcrogueface.html" "$docroot/index.html"
# Keep the .html name too: the build and the docs refer to it.
cp "$build_dir/mcrogueface.html" "$docroot/mcrogueface.html"
tar --owner=101 --group=101 --numeric-owner --sort=name --mtime='@0' \
    -cf "$work/layer.tar" -C "$work/stage" usr

if [ "$dry" = "--dry-run" ]; then
    tar -tvf "$work/layer.tar"
    exit 0
fi

login
"$crane" append --base "$base" --new_layer "$work/layer.tar" --new_tag "$ref:$sha"
"$crane" mutate "$ref:$sha" --tag "$ref:$sha" \
    --label "org.opencontainers.image.revision=$sha" \
    --label "org.opencontainers.image.source=${IMAGE_SOURCE:-https://dev.ffwf.net/forgejo/john/McRogueFace}" \
    --user 101 --exposed-ports 8080
echo "pushed $ref:$sha ($("$crane" digest "$ref:$sha"))"
