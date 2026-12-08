#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -uo pipefail
if (($# == 0)); then exit 2; fi
log=$(mktemp) || exit 2
trap 'rm -f -- "$log"' EXIT
"$@" 2>&1 | tee "$log"
codes=("${PIPESTATUS[@]}")
if [[ ${codes[1]} != 0 ]]; then exit 2; fi
python3 scripts/core-acceptance.py "$log" "${codes[0]}"
