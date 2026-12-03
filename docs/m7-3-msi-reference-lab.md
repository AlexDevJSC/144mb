# M7.3 — separate MSI generation from installer acceptance

Observed on physical Fedora 45, main 2b15df7, lab issue #239
comment 7383763218: regression exit 0; all three MSI tests failed before
the runtime was invoked. msibuild failed in the first File import with
SIGSEGV, libgsf insufficient memory and cache_infile_structure messages.
That is not proof of insufficient physical memory or an identified
libgsf bug. The Ubuntu CI on PR #251 passed the same three tests.

The independent generator now records inherited resource limits, selected
/proc memory and seccomp fields, cgroup2 memory limits/events when visible,
package versions and linked libraries. It runs only the synthetic MSI
operations. It does not change limits, systemd, security, or privileges.
A generator failure is a distinct result; do not silently retry or skip.

The reference-generation workflow uses msibuild on Ubuntu CI, generates
three real compound documents (payload, standard, custom), verifies each
through the original installer acceptance assertions and publishes a
compact manifest only after passing. Each contains the original payload,
an exact SHA256 and length, bounded compressed MSI bytes, generator
revision and environment. The consumer validates all three before use.
The MSI bytes are not fabricated; do not publish reference data unless
the generation workflow actually passed. No custom action is executed.
The reader still uses the real local msiinfo, so a parser failure in
Fedora remains a real engine/provider failure, never masked by a reference.

Until a verified manifest has been pinned to the repository, the original
required test continues to generate its fixtures on the host. A pinned
reference mode is available via --reference-bundle; use it for the
physical lab only after obtaining verified CI output.
