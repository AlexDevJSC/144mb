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

## Verified reference

CI run 47149978727, job 144408424044, generator revision
f862ee28f104934687d2c9d4efbbd7d9e40ba5f7, passed generation and all
three acceptance tests (1.550 s). The exact compact manifest printed
after verification is committed as tests/reference/msi-reference.json.
It contains 4608-byte payload, 5632-byte standard, and 4608-byte
custom-action packages, with SHA256 of each original MSI. No generated
fixture is altered on Fedora.

The existing required application target now runs the live generator
diagnostic, independent msiinfo table/stream reader, and all three real
installer acceptance tests with the pinned packages. The summary records
MSI_RESULT GENERATOR=<exit> READER=<exit> ENGINE=<exit>. Reader and
engine must both pass; generator failure is explicitly non-gating for
engine acceptance, not converted to a toolchain PASS. The separate
diagnose-nt-msi-generator target still fails on generator error, and
the independent MSI generation CI workflow still requires generation
and all three tests to pass. The optional original live MSI tests also
remain available. This separation is intentional so an external fixture
generator crash cannot prevent actual installer testing. A local parser
failure remains a hard failure. Physical validation is pending.
