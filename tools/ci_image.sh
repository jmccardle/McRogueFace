#!/usr/bin/env bash
# Build the playground's web image WITHOUT a docker daemon (CI runners have none) and push it.
#
#   tools/ci_image.sh BUILD_DIR SHA SLUG [--dry-run]
#
# The image is the pinned nginx-unprivileged base plus ONE layer: the web build at
# /usr/share/nginx/html/, owned by 101:101 (the base's nginx user), index.html at the docroot
# (the build's own entry point is mcrogueface.html). Pushed as REGISTRY/REPO:<sha> and :<slug>.
# --dry-run builds the layer tar only and prints its listing (no crane, no network).
# Env: REGISTRY_USER, REGISTRY_TOKEN (push); CRANE (default: crane); IMAGE_REGISTRY, IMAGE_REPO.
set -euo pipefail

build_dir=${1:?build dir}; sha=${2:?commit sha}; slug=${3:?tag slug}; dry=${4:-}
registry=${IMAGE_REGISTRY:-forge.goblincorps.com}
repo=${IMAGE_REPO:-john/mcrogueface-web}
crane=${CRANE:-crane}
# Pinned by digest, as the platform specifies: a moved tag cannot change what we ship.
base='docker.io/nginxinc/nginx-unprivileged:1.29-alpine@sha256:0c79d56aee561a1d81c63f00eee5fb5fe29279560cdc55e91425133104c7fbe6'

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

: "${REGISTRY_USER:?}" "${REGISTRY_TOKEN:?}"
printf '%s' "$REGISTRY_TOKEN" | "$crane" auth login "$registry" -u "$REGISTRY_USER" --password-stdin

ref="$registry/$repo"
"$crane" append --base "$base" --new_layer "$work/layer.tar" --new_tag "$ref:$sha"
"$crane" mutate "$ref:$sha" --tag "$ref:$sha" \
    --label "org.opencontainers.image.revision=$sha" \
    --label "org.opencontainers.image.source=${IMAGE_SOURCE:-https://dev.ffwf.net/forgejo/john/McRogueFace}" \
    --user 101 --exposed-ports 8080
if [ "$slug" != "$sha" ]; then
    "$crane" tag "$ref:$sha" "$slug"
fi
echo "pushed $ref:$sha and :$slug ($("$crane" digest "$ref:$sha"))"
