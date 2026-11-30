#!/usr/bin/env bash
set -euo pipefail
# DNF package names are a proposal; verify availability in the actual Fedora repositories.
core=(gcc gcc-c++ make python3 git pkgconf-pkg-config binutils kernel-headers glibc-devel)
libs=(openssl-devel sqlite-devel libicu-devel libffi-devel libunwind-devel liburing-devel fuse3-devel libselinux-devel libseccomp-devel libcurl-devel vulkan-loader-devel spirv-tools-devel wayland-devel SDL2-devel pipewire-devel FAudio-devel fluidsynth-devel gstreamer1-devel ffmpeg-free-devel freetype-devel harfbuzz-devel fontconfig-devel libusb1-devel cups-devel)
if [[ ${1:-} == --install ]]; then
  sudo dnf install "${core[@]}" "${libs[@]}"
else
  printf '%s\n' 'Proposed dependencies (check names in Fedora before installing):' "${core[@]}" "${libs[@]}"
fi
