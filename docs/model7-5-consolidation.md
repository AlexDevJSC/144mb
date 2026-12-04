# Model 7.5 — consolidation first increment

Base c8a498ea (M7.4.2 PR 257), physical lab 7407840492:
both Bubblewrap probes and 5 argument tests pass. Application now
fails with unsupported NT name/internal metadata before the expected
exit 42. The runtime creates :ntnative-file-leases under C:; the old
snapshot path rejects all colon names and all user xattrs. Exact
offending entry was not captured in the old log.

This increment implements a bounded offline native FS4 snapshot adapter:
- exact root-only lease directory; all entries must be recognized, pinned,
  same mount, owner-private, single link, and locked. Empty WAL only.
  Reject pending/unsupported dispositions, unknown entries and active OFD
  leases. Never delete source metadata. Destination regenerates locks.
- validated DOS83 entry alias is rebound to new parent inode, known data
  xattrs winattrs/birthtime preserved in snapshot manifest; reject stale/
  unknown keys, collisions, security descriptors, ADS and supervised FS4.
  Legacy aliases only when matching current entry alias. No authority
  inferred from an arbitrary filename. Foreign Wine import remains strict.
- source profile idle guard and before/after checks retained. No guarantee
  against arbitrary noncooperating same-UID host writers. Bound to 256
  lease records; large, pending or unsupported profiles fail explicitly.
- ANSI mutex wrappers on existing local ASCII namespace; W length bound;
  tests for A/W identity, recursive acquisition, close, unsupported names.
- TLS negative hostname and payload hash tests; existing downgrade,
  trust and offline tests retained. This is artifact SHA256, not SPKI
  pinning and not a Schannel implementation.

## Additional functional foundations

The existing local MUTANT now uses the common transition core in
nt_mutant_state.h (preflight, acquire, recursive release, abandon,
limit and invalid-state checks). The core accepts 64-bit owner identities
but current local owner remains host TID; this is not remote identity
registration. The same wait_lock and atomic wait preflight are retained.
The generic rights mapping is reused by local access and a separately
tested ACL admission helper. That helper accepts only a caller-authenticated
token, rejects MAXIMUM_ALLOWED rather than guessing, and is not wired to
a guest or broker IPC entrypoint. make check-nt-mutant-state exercises
owner generation distinction, recursion, abandonment, denial and malformed
SD. No cross-process MUTANT is exposed. Source and destination manifests
are compared after each metadata copy; live OFD leases tested directly.

## Remaining contracts (not implemented by this increment)

M75-SYNC: complete Windows 88-case differential (13 existing emitter
cases); owner-held lifetime, abnormal thread exit, wait-all alias
and recursion edge cases. Keep reference oracle data unchanged.

M75-BROKER: broker v2 has sections, events and semaphores only. Design
v3 owner identity based on authenticated process connection and unique
thread generation, never a guest PID/TID claim. Broker must own grants
and mutable remote mutant state; validate all operands before atomic
WaitAll; owner reference survives last handle; observe thread death as
well as process death. NTSYNC optional only after equivalence test;
pidfd alone does not prove thread death. No shared writable authorization
metadata. No fallback to local if a named broker operation fails.
Test independent PE processes, recursive owner, SIGKILL, TID reuse,
abandonment, WaitAll, duplicate/close, transport failure.

M75-ACL: reuse nt_acl_access_check_mapped, with object-specific access
mapping and token from authenticated broker/UIDM; no guest SID assertion.
Validate SD, fail closed for unsupported ACL, hold descriptor and grants
under same broker authority; WRITE_DAC changes do not increase existing
handle grants. Local and remote custom mutex ACL not yet admitted.

M75-NAMESPACE: local ASCII only; explicit unsupported global/Unicode
hierarchy; design session-bound directory handles, typed collisions,
case flags, query names, authenticated scope. No mapping to host paths.

M75-QA: exact SHA CI, physical Fedora full with no mandatory skips,
separate physical GPU/audio; no beta until acceptance. Run
make -j2 check check-pe, make check-pe-import,
make check-m7-app-lifecycle and check-nt-environment. No local execution
of remote repository available during authoring; CI/lab requested.
