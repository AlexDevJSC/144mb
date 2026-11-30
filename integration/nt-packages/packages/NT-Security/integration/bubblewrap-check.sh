#!/usr/bin/env bash
set -euo pipefail
command -v bwrap >/dev/null || exit 3
# Probe namespace support only. No untrusted PE is launched and no host directory is writable.
exec bwrap --unshare-all --die-with-parent --new-session --ro-bind /usr /usr --ro-bind /lib /lib --ro-bind-try /lib64 /lib64 --proc /proc --dev /dev -- /usr/bin/true
