#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Only called by the outer Lab 1.0 make. Keep the original result, all
# output, and jobserver descriptors (the recipe is marked recursive).
set -uo pipefail
if [[ $# -lt 1 ]]; then exit 2; fi
log=$(mktemp) || exit 2
trap 'rm -f -- "$log"' EXIT
"$@" 2>&1 | tee "$log"
codes=("${PIPESTATUS[@]}")
python3 scripts/report-lab-omissions.py "$log" "${codes[0]}" "${codes[1]}" || exit 2
if [[ ${codes[1]} != 0 ]]; then exit 2; fi
exit "${codes[0]}"
