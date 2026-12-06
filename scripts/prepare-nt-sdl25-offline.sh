#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Offline-only provisioning from pinned, committed sources; no host writes.
set -euo pipefail
export LC_ALL=C
if [[ $# != 1 ]]; then echo "usage: $0 OUTPUT_DIRECTORY" >&2; exit 2; fi
root=$(cd "$(dirname "$0")/.." && pwd -P)
bundle="$root/third_party/nt-sdl25"
out=$(realpath -m -- "$1")
for cmd in gcc python3 flock sha256sum readelf install; do
    command -v "$cmd" >/dev/null || { echo "BLOCKED: missing offline build tool $cmd" >&2; exit 2; }
done
mkdir -p -- "$out"
exec 9>"$out/.prepare.lock"
flock 9
unset LD_PRELOAD SDL_DYNAMIC_API SDL3_DYNAMIC_API
python3 "$root/scripts/verify-provider-source.py" "$bundle"
python3 - <<'PY'
import ctypes
try:
    sdl = ctypes.CDLL("libSDL3.so.0")
    version = sdl.SDL_GetVersion()
    if version < 3002012:
        raise RuntimeError("SDL3 >= 3.2.12 required")
    print("NTSDL25 offline SDL3 runtime={}".format(version))
except (OSError, RuntimeError) as error:
    raise SystemExit("BLOCKED: " + str(error))
PY
key=$( { sha256sum "$bundle/source-lock.json" "$root/scripts/patch-nt-sdl25.py" "$root/scripts/verify-provider-source.py" "$root/scripts/prepare-nt-sdl25-offline.sh" | cut -d" " -f1; gcc -dumpmachine; gcc -dumpfullversion -dumpversion; } | sha256sum | cut -d" " -f1)
lib="$out/libSDL2-2.0.so.0"
if [[ -f $lib && ! -L $lib && -f $out/provider.version && -f $out/provider.sha256 ]] &&
   [[ $(cat "$out/provider.version") == "$key" ]] &&
   [[ $(wc -l < "$out/provider.sha256") == 3 ]] &&
   grep -Eq '^[0-9a-f]{64}  libSDL2-2\.0\.so\.0$' "$out/provider.sha256" &&
   grep -Eq '^[0-9a-f]{64}  LICENSE\.txt$' "$out/provider.sha256" &&
   grep -Eq '^[0-9a-f]{64}  LICENSE\.SDL3\.txt$' "$out/provider.sha256" &&
   (cd "$out" && sha256sum --check --status provider.sha256); then
    echo "NTSDL25 offline reuse $lib"
    exit 0
fi
work=$(mktemp -d "$out/.offline.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
cp -a -- "$bundle" "$work/source"
python3 "$root/scripts/verify-provider-source.py" "$work/source"
python3 "$root/scripts/patch-nt-sdl25.py" "$work/source/sdl2-compat"
compat="$work/source/sdl2-compat"
headers="$work/source/SDL3/include"
flags=(-DNDEBUG -D_THREAD_SAFE -D_REENTRANT -DSDL_INCLUDE_STDBOOL_H -fPIC -fvisibility=hidden -O2 -Wall)
# Match upstream src/Makefile.linux on Linux; X11 is optional for the
# Wayland/offscreen lab and is enabled whenever the host headers exist.
if printf "#include <X11/Xlib.h>\n" | gcc -E -x c - >/dev/null 2>&1; then
    flags+=(-DSDL2COMPAT_HAVE_X11)
    echo "NTSDL25 offline X11 headers present"
else
    echo "NTSDL25 offline X11 backend disabled (Wayland/offscreen only)"
fi
gcc "${flags[@]}" -I"$headers" -c "$compat/src/sdl2_compat.c" -o "$work/compat.o"
gcc "${flags[@]}" -I"$headers" -c "$compat/src/dynapi/SDL_dynapi.c" -o "$work/dynapi.o"
gcc -shared -Wl,-soname,libSDL2-2.0.so.0 -Wl,--no-undefined -Wl,-z,relro,-z,now \
    "$work/compat.o" "$work/dynapi.o" -ldl -o "$work/libSDL2-2.0.so.0"
readelf -d "$work/libSDL2-2.0.so.0" | grep -F "Library soname: [libSDL2-2.0.so.0]"
readelf -Ws "$work/libSDL2-2.0.so.0" > "$work/symbols"
for symbol in SDL_GetVersion SDL_PushEvent SDL_PeepEvents SDL_PollEvent; do
    grep -Eq "[[:space:]]GLOBAL[[:space:]]+DEFAULT[[:space:]]+[0-9]+[[:space:]]+$symbol$" "$work/symbols"
done
install -m 0644 "$compat/LICENSE.txt" "$work/LICENSE.txt"
install -m 0644 "$work/source/SDL3/LICENSE.txt" "$work/LICENSE.SDL3.txt"
printf "%s\n" "$key" > "$work/provider.version"
(cd "$work" && sha256sum libSDL2-2.0.so.0 LICENSE.txt LICENSE.SDL3.txt > provider.sha256)
chmod 0755 "$work/libSDL2-2.0.so.0"
for file in libSDL2-2.0.so.0 LICENSE.txt LICENSE.SDL3.txt provider.version provider.sha256; do
    mv -Tf -- "$work/$file" "$out/$file"
done
echo "NTSDL25 offline prepared $lib"
