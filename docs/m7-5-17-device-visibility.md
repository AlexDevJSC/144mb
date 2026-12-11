# M7.5.17 — FUSE/NTSYNC visibility diagnostic

Base: b13770178ce24f92d88581fe05476035e56bb972. Fedora full 2026-12-09: https://github.com/AlexDevJSC/144mb/issues/239#issuecomment-7548028354

Both nodes were ENOENT, sysfs NOT_VISIBLE, service NOT_OBSERVED. This does
not establish whether the host has the drivers loaded. Read the fixed names
from /proc/misc and /proc/modules in addition to the existing node, sysfs,
and open checks. Only bounded enums are emitted and retained in the report.

- REGISTERED_NODE_MISSING: registration observed, node missing in this view.
  Distinguishes kernel registration from node availability, not service policy
  or host node existence.
- MODULE_LISTED_REGISTRATION_UNCONFIRMED: module listed, registration not observed.
- HOST_OBSERVATION_REQUIRED: neither registration nor module observed; filtered
  proc/sys views and built-in drivers make host absence inconclusive.
- SERVICE_REPORTED_PRESENT_NODE_MISSING: service marker is a diagnostic hint only.
- ACCESS_DENIED: observed access error; no policy bypass.
- OPEN_OK_NOT_ACCEPTANCE: existing verified open succeeded; still not a real mount/ioctl.

Run the same reviewed script on the host (outside Bubblewrap) as the normal
user: python3 scripts/lab-kernel-devices.py
Compare with the exact revision's full Lab output M7513_DEVICE_SUMMARY.
The host snapshot requires an authorized host-side invocation if the current
agent exposes no host observations. No changes to agent/service, device
binding, permissions, module loading, SELinux, or runtime. No mknod.
The existing full gate and physical acceptance markers remain unchanged.

Tests: existing check-lab-device-diagnostics and report unit tests;
new negative cases for unavailable listings, name matching, missing nodes,
module-only evidence, denied access, and untrusted diagnostic enums.
No local execution performed here; CI and exact-SHA Fedora full pending.
