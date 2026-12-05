#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Prepare a private, version-pinned provider in a caller-owned build directory.
set -euo pipefail
if [[ $# != 1 ]]; then echo "usage: $0 OUTPUT_DIRECTORY" >&2; exit 2; fi
root=$(cd "$(dirname "$0")/.." && pwd -P)
out=$(realpath -m -- "$1")
mkdir -p -- "$out"
exec 9>"$out/.prepare.lock"
flock 9
sha=e4df8a55f20da762290a78c2bbe8f8d89d01486a
lib="$out/libSDL2-2.0.so.0"
manifest="$out/provider.sha256"
key="$sha $(sha256sum "$root/scripts/patch-nt-sdl25.py" | cut -d" " -f1)"
if [[ -f $lib && -f $manifest && -f $out/provider.version && -f $out/LICENSE.txt ]] &&
   [[ $(cat "$out/provider.version") == "$key" ]] &&
   (cd "$out" && sha256sum --check --status provider.sha256); then
    echo "NTSDL25 reuse private build $lib" >&2
    exit 0
fi
for cmd in git cmake pkg-config python3 tar; do
    command -v "$cmd" >/dev/null || { echo "NTSDL25 BLOCKED: missing $cmd; provision SDL3 build dependencies outside lab sandbox" >&2; exit 2; }
done
pkg-config --atleast-version=3.2.12 sdl3 || { echo "NTSDL25 BLOCKED: SDL3 development files >=3.2.12 required" >&2; exit 2; }
work=$(mktemp -d "$out/.prepare.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
if ! bash "$root/scripts/fetch-nt-sdl25-source.sh" "$work/source.tar.gz"; then
    echo "NTSDL25 BLOCKED: pinned source unavailable; provision provider outside isolated lab, do not relax network policy" >&2
    exit 2
fi
tar -xzf "$work/source.tar.gz" -C "$work"
python3 "$root/scripts/patch-nt-sdl25.py" "$work/sdl2-compat"
cmake -S "$work/sdl2-compat" -B "$work/build" -DCMAKE_BUILD_TYPE=Release \
    -DSDL2COMPAT_TESTS=OFF -DSDL2COMPAT_INSTALL=OFF -DCMAKE_SKIP_RPATH=ON
cmake --build "$work/build" --target SDL2 --parallel 2
test -f "$work/build/libSDL2-2.0.so.0"
install -m 0755 "$work/build/libSDL2-2.0.so.0" "$work/libSDL2-2.0.so.0"
install -m 0644 "$work/sdl2-compat/LICENSE.txt" "$work/LICENSE.txt"
printf "%s\n" "$key" > "$work/provider.version"
(cd "$work" && sha256sum libSDL2-2.0.so.0 LICENSE.txt > provider.sha256)
for file in libSDL2-2.0.so.0 LICENSE.txt provider.version provider.sha256; do
    mv -T -- "$work/$file" "$out/$file"
done
echo "NTSDL25 prepared $lib" >&2
