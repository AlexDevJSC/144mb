#!/usr/bin/env bash
set -euo pipefail
[[ -f /sys/fs/cgroup/cgroup.controllers ]] || { echo 'cgroups v2 unavailable'; exit 3; }
rel=$(awk -F: '$1==0 {print $3}' /proc/self/cgroup)
root="/sys/fs/cgroup$rel"
for k in cpu.max memory.max memory.events pids.max; do
  if [[ -r "$root/$k" ]]; then printf '%s: ' "$k"; cat "$root/$k"; fi
done
