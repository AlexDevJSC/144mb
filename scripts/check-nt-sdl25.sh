#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Experimental private SDL2 ABI over SDL3. Never install system libraries.
set -euo pipefail
cd "$(dirname "$0")/.."
mode=probe
if [[ $# == 1 && $1 == --runtime ]]; then mode=runtime
elif [[ $# != 0 ]]; then echo "Usage: bash scripts/check-nt-sdl25.sh [--runtime]" >&2; exit 2; fi
if [[ $(id -u) == 0 && ${CI:-} != true ]]; then echo "Run without root." >&2; exit 2; fi
unset LD_LIBRARY_PATH LD_PRELOAD
export SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
sha=e4df8a55f20da762290a78c2bbe8f8d89d01486a
git init -q "$work/source"
git -C "$work/source" fetch --depth=1 https://github.com/libsdl-org/sdl2-compat.git "$sha"
git -C "$work/source" checkout --detach FETCH_HEAD
test "$(git -C "$work/source" rev-parse HEAD)" = "$sha"
pkg-config --atleast-version=3.2.12 sdl3
echo "NTSDL25 SDL3=$(pkg-config --modversion sdl3) source=$sha"
make BUILD_DIR="$work/probe" "$work/probe/sdl-wheel-abi-test"
probe="$work/probe/sdl-wheel-abi-test"
provider() {
    ldd "$probe" | awk '$1 == "libSDL2-2.0.so.0" {print $3}'
}
baseline=$(provider)
test -f "$baseline"
echo "NTSDL25 system provider=$baseline"
run_probe() {
    local label=$1 rc=0 log="$work/$1.log"
    shift
    timeout 30s "$@" "$probe" >"$log" 2>&1 || rc=$?
    cat "$log"
    echo "NTSDL25 $label exit=$rc"
    case "$rc" in
      0) grep -Fxq 'M752_RESULT standalone PASS failures=0' "$log" || return 2 ;;
      1) grep -Eq '^M752_RESULT standalone FAIL failures=[1-9][0-9]*$' "$log" || return 2 ;;
      *) return "$rc" ;;
    esac
    return "$rc"
}
baseline_rc=0
run_probe system env || baseline_rc=$?
if [[ $baseline_rc != 0 && $baseline_rc != 1 ]]; then exit "$baseline_rc"; fi
build_private() {
    local target=$1
    cmake -S "$work/source" -B "$work/$target" -DCMAKE_BUILD_TYPE=Release \
      -DSDL2COMPAT_TESTS=OFF -DSDL2COMPAT_INSTALL=OFF
    cmake --build "$work/$target" --target SDL2 --parallel 2
}
private_dir() {
    local lib
    lib=$(find "$work/$1" -name 'libSDL2-2.0.so.0' -print -quit)
    test -n "$lib" && test -f "$lib" || return 1
    dirname "$lib"
}
check_provider() {
    local dir=$1 actual
    actual=$(LD_LIBRARY_PATH="$dir" provider)
    test -n "$actual" && test -f "$actual"
    test "$(realpath "$actual")" = "$(realpath "$dir/libSDL2-2.0.so.0")"
    echo "NTSDL25 private provider=$actual"
}
build_private original
original_dir=$(private_dir original)
check_provider "$original_dir"
original_rc=0
run_probe original env LD_LIBRARY_PATH="$original_dir" || original_rc=$?
if [[ $original_rc != 0 && $original_rc != 1 ]]; then exit "$original_rc"; fi
python3 - "$work/source/src/sdl2_compat.c" <<'PY'
from pathlib import Path
import sys
p = Path(sys.argv[1])
s = p.read_text()
old = """        event3->wheel.x = (float)event2->wheel.x;
        event3->wheel.y = (float)event2->wheel.y;
"""
new = old + """        event3->wheel.integer_x = event2->wheel.x;
        event3->wheel.integer_y = event2->wheel.y;
"""
if s.count(old) != 1:
    raise SystemExit("unexpected upstream wheel converter; refusing patch")
p.write_text(s.replace(old, new))
PY
git -C "$work/source" diff --check
git -C "$work/source" diff
build_private patched
patched_dir=$(private_dir patched)
check_provider "$patched_dir"
run_probe patched env LD_LIBRARY_PATH="$patched_dir"
test "$(realpath "$(provider)")" = "$(realpath "$baseline")"
echo "NTSDL25 summary system=$baseline_rc original=$original_rc patched=0"
if [[ $baseline_rc != 1 || $original_rc != 1 ]]; then
    echo "NTSDL25 baseline already passed: causal reproduction not established"
    exit 1
fi
echo "NTSDL25 upstream control failed and corrected control passed"

# Separate executable processes use the same private provider from start to
# finish. No guest control, host installation or changes to Bubblewrap.
if [[ $mode == probe ]]; then exit 0; fi
runtime="$work/runtime"
export SDL_AUDIODRIVER=dummy
export LD_LIBRARY_PATH="$patched_dir"
# Verify every SDL-dependent host binary before running the targeted gates.
bins=(desktop-test dialog-test pe-desktop-host wheel-diagnostic-test
      sdl-wheel-abi-test pe-external-host native-audio-test xinput-test
      dinput-test x3daudio-test)
build_targets=()
for bin in "${bins[@]}"; do build_targets+=("$runtime/$bin"); done

make -j2 BUILD_DIR="$runtime"  "${build_targets[@]}"
for bin in  "${bins[@]}"; do
    actual=$(ldd "$runtime/$bin" | awk '$1 == "libSDL2-2.0.so.0" {print $3}')
    test -n "$actual" && test -f "$actual"
    test "$(realpath "$actual")" = "$(realpath "$patched_dir/libSDL2-2.0.so.0")"
    echo "NTSDL25 runtime-provider $bin=$actual"
done
# Lavapipe is an explicit software graphics fixture; not hardware evidence.
icd=$(find /usr/share/vulkan/icd.d -name 'lvp_icd*.json' -print -quit)
test -n "$icd" && test -f "$icd"
export VK_DRIVER_FILES="$icd"
export NT_HOST_GPU_PREFERENCE=cpu
failed=0
run_gate() {
    local target=$1 rc=0 log="$work/$1.runtime.log"
    make -j2 BUILD_DIR="$runtime" "$target" >"$log" 2>&1 || rc=$?
    cat "$log"
    if [[ $rc != 0 ]]; then
        echo "NTSDL25 runtime-gate $target FAIL exit=$rc"
        failed=1
    elif grep -Ei '^[[:space:]]*(SKIP(PED)?|BLOCKED)([[:space:]:]|$)' "$log"; then
        echo "NTSDL25 runtime-gate $target BLOCKED omissions"
        failed=1
    else
        echo "NTSDL25 runtime-gate $target PASS"
    fi
}
for target in check-desktop check-audio-required check-xinput check-pe-xinput \
    check-dinput check-pe-dinput check-pe-waveout check-pe-wasapi \
    check-x3daudio check-pe-x3daudio check-pe-xaudio check-pe-displayconfig \
    check-pe-wic check-pe-graphics check-pe-platform \
    check check-pe check-pe-import; do
    run_gate "$target"
done
# Leave ordinary Linux applications on their original provider.
unset LD_LIBRARY_PATH
test "$(realpath "$(provider)")" = "$(realpath "$baseline")"
echo "NTSDL25 runtime-result=$failed (0=all selected gates passed; not physical Fedora)"
exit "$failed"
