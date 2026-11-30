#!/usr/bin/env bash
set -euo pipefail
[[ $# == 1 ]] || { echo 'Usage: integrate_repo.sh /path/144mb' >&2; exit 2; }
root=$(realpath -e "$1"); here=$(cd -- "$(dirname -- "$0")/.." && pwd)
[[ -f "$root/Makefile" && -d "$root/src/runtime" && -d "$root/src/pe" ]] || { echo 'Target does not look like the NT repository' >&2; exit 2; }
dest="$root/integration/nt-packages"
[[ ! -e "$dest" ]] || { echo 'Target already exists; refusing overwrite' >&2; exit 2; }
mkdir -p "$dest"
for x in Makefile README.md LICENSE modules.json upstream-sources.json packages tools tests include integration packaging; do cp -a -- "$here/$x" "$dest/"; done
printf 'Copied to %s. No runtime files or top-level Makefile changed.\n' "$dest"
