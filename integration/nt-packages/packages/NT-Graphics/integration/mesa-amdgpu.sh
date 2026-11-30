#!/usr/bin/env bash
set -euo pipefail
printf '%s\n' 'DRM devices and Linux drivers:'
for d in /sys/class/drm/card[0-9]*; do
  [[ -e "$d/device/driver" ]] || continue
  printf '%s: %s\n' "$d" "$(readlink -f "$d/device/driver")"
done
command -v vulkaninfo >/dev/null || { echo 'Missing vulkan-tools' >&2; exit 3; }
exec vulkaninfo --summary
