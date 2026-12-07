# M7.5.10 — regression visibility and standalone token topology

Base 4872cbd79a804c811db4260a037ac5c9c7ba760f (M7.5.9 merged). Combines the planned M7.5.10
and M7.5.11. Physical report #239 comment 7486119376 confirms exit 0
for all seven phases but regression omissions; its last log fragment
contains only PE imports, not the omitted lines. Do not infer the
physical omissions from hosted CI.

Hosted Fedora M754 job 146633630214 on M7.5.8 logged seven distinct
omissions: mounted FUSE (/dev/fuse/fusermount3 unavailable), host lease
lifecycle (root intentionally rejected), NTSYNC device unavailable,
positive priority boost (unprivileged/not opted in), positive multithread
priority transition (cannot safely restore nice), process group inheritance
(one allowed Linux CPU group), legacy large junction xattr (FS limit).
These are hosted observations, not proof that all seven occur on the laptop.

The existing Lab 1.0 agent is not upgraded. In its fixed HOME=/home/lab,
an explicit make invocation containing check is wrapped once; the inner
make runs exactly the requested goals, preserves jobserver, output and
exit status. A bounded summary at the end records explicit SKIP/BLOCKED
lines with counts and any truncation. No omissions are removed, no
permissions granted, no device access or tests silently skipped. Other
environments retain the original Makefile. If a phase does not invoke
check this wrapper does not classify it. A zero exit without markers
is not a universal compatibility certification.

Token evidence: original Windows 26300 normal probe returns Limited=3,
non-elevated, medium integrity. The reference is a split UAC token.
The runtime's standalone token is Default=1, non-elevated, with no linked
Full token. Returning 3 without a linked token would be false. Explicit
named topology and linked-token rejection retain current runtime policy.
Real PE fixture adds checks on primary, read-only and duplicated token,
short buffer, no fabricated linked handle, no handle leak. The linked
query's NOT_SUPPORTED is an NT Native contract, not an observed Windows
error. Strict differential remains 19/20; standalone contract PASS is
reported independently. No reference changes or privilege elevation.
Full split UAC topology requires authenticated UIDM/broker policy and
separate Windows observations, not a numeric substitution.

Acceptance: run Python omission tests, shell syntax and make wrapper
controls, then existing CI and Fedora full exact SHA. Require an actual
M7510_REGRESSION report with real omitted cases and a successful PE
security fixture. No claims of physical GPU/audio or resolution of the
listed environment blockers. No new dependencies or licenses.
