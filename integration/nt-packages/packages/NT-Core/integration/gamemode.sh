#!/usr/bin/env bash
set -euo pipefail
(( $# )) || { echo 'Usage: gamemode.sh PROGRAM [ARGS]' >&2; exit 2; }
command -v gamemoderun >/dev/null || { echo 'Missing gamemode' >&2; exit 3; }
exec gamemoderun "$@"
