#!/usr/bin/env bash
set -euo pipefail
command -v dxc >/dev/null || { echo 'DXC not installed' >&2; exit 3; }
exec dxc "$@"
