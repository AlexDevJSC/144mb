# M7.3 — MSI provider trust under the lab sandbox

Physical evidence: issue 239 comment 7384940881, ec17f50:
GENERATOR=1 READER=0 ENGINE=1. The real local msiinfo reads all three
verified packages, but ntnative-provision refuses it before execution.
The earlier message did not distinguish file type, UID or mode.
The current patch logs the exact fixed system path ownership and modes,
effective IDs, uid_map/gid_map, overflowuid and read-only mount flags.
No credentials or arbitrary host paths are collected.

Preserve the fail-closed root-owned system-provider policy. An
unmapped UID (commonly 65534) cannot prove root ownership: all unmapped
owners can appear identical. Read-only mount status alone is not
evidence of host-root provenance either. Do not accept every overflow
UID or every executable owned by the current user.

The provider now opens only /usr/bin/msiinfo without following the last
symlink, validates the opened inode, rejects nonregular, nonexecuting,
setuid/setgid or group/world writable files, and executes the same
descriptor through /proc/self/fd with the original bounded environment
and resource limits. No external path override, chmod, chown, sudo or
sandbox changes. Five admission regressions are mandatory.

This change strengthens admission and identifies the precise remaining
blocker; it does not yet admit an unmapped system owner. If physical
evidence confirms unmapped ownership, the missing host provenance must
be supplied by the trusted outer launcher before entering the user
namespace, or by an independently authenticated pinned provider with
verified dependencies. Neither is assumed present. The existing lab
protocol cannot carry arbitrary commands or modify its service.
A positive physical engine result is still required.
