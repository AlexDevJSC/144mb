#!/usr/bin/env bash
set -euo pipefail
command -v x86_64-w64-mingw32-gcc >/dev/null || { echo 'Missing MinGW-w64 AMD64 compiler' >&2; exit 3; }
exec x86_64-w64-mingw32-gcc "$@"
