#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Native SDL2 is unchanged on other distros. Fedora 45+ uses private SDL2 ABI.
set -euo pipefail
if (( $# < 1 )); then exit 2; fi
root=$(cd "$(dirname "$0")/.." && pwd -P)
build=$(realpath -e -- "$1")
shift
if [[ -r /etc/os-release ]]; then . /etc/os-release
elif [[ -r /usr/lib/os-release ]]; then . /usr/lib/os-release
else echo "NTSDL25 BLOCKED: cannot identify host distribution" >&2; exit 2; fi
if [[ ${ID:-} != fedora || ! ${VERSION_ID:-} =~ ^[0-9]+$ ]] || (( VERSION_ID < 45 )); then
    exec python3 "$root/tests/run_wheel_diagnostics.py" "$build" "$@"
fi
unset LD_PRELOAD
resolve_sdl() {
    ldd "$1" | awk '$1 == "libSDL2-2.0.so.0" {print $3; next} $1 ~ /\/libSDL2-2\.0\.so\.0$/ {print $1}'
}
probe="$build/sdl-wheel-abi-test"
system=$(env -u LD_LIBRARY_PATH ldd "$probe" | awk '$1 == "libSDL2-2.0.so.0" {print $3}')
test -n "$system" && test -f "$system"
system=$(realpath "$system")
actual=$(resolve_sdl "$probe")
test -n "$actual" && test -f "$actual"
actual=$(realpath "$actual")
if [[ -n ${NTSDL25_PROVIDER_DIR:-} ]]; then
    provider=$(realpath -e "$NTSDL25_PROVIDER_DIR")
elif [[ $actual != "$system" ]]; then
    # CI and RPM check already supplied the corrected private build.
    provider=$(dirname "$actual")
elif [[ -f /usr/lib64/ntnative/sdl25/libSDL2-2.0.so.0 ]]; then
    provider=/usr/lib64/ntnative/sdl25
else
    provider="$build/nt-sdl25"
    # The v1 lab intentionally has no network and no /etc/os-release.
    # Never attempt a network fetch from that isolation boundary.
    if [[ ! -r /etc/os-release && ! -f $provider/provider.sha256 ]]; then
        echo "NTSDL25 BLOCKED: offline lab needs the verified private RPM provider installed on its host" >&2
        exit 2
    fi
    bash "$root/scripts/prepare-nt-sdl25.sh" "$provider"
fi
expected=$(realpath -e "$provider/libSDL2-2.0.so.0")
test "$expected" != "$system"
export LD_LIBRARY_PATH="$provider${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
for bin in sdl-wheel-abi-test wheel-diagnostic-test desktop-test dialog-test pe-desktop-host; do
    if [[ ! -f $build/$bin && $# == 1 && $1 == --diagnostics-only ]]; then continue; fi
    found=$(resolve_sdl "$build/$bin")
    test -n "$found" && test -f "$found"
    test "$(realpath "$found")" = "$expected"
    echo "NTSDL25 desktop-provider $bin=$found"
done
exec python3 "$root/tests/run_wheel_diagnostics.py" "$build" "$@"
