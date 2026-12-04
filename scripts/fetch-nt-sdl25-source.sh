#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Source preparation only: no installation, credentials or runtime download.
set -euo pipefail
if [[ $# != 1 ]]; then echo "usage: $0 SOURCE_ARCHIVE.tar.gz" >&2; exit 2; fi
out=$(realpath -m -- "$1")
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
sha=e4df8a55f20da762290a78c2bbe8f8d89d01486a
git init -q "$work/source"
git -C "$work/source" fetch --depth=1 https://github.com/libsdl-org/sdl2-compat.git "$sha"
test "$(git -C "$work/source" rev-parse FETCH_HEAD)" = "$sha"
git -C "$work/source" archive --format=tar.gz --prefix=sdl2-compat/ "$sha" > "$out"
echo "NTSDL25 source=$sha archive=$out"
