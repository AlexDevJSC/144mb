# M7.4.2 — application lifecycle P0

Fedora main f9f9557b, issue 239 comment 7407574879: external PE fixture
runs successfully, but lifecycle exits 77. The old Python command
omitted the destination of --ro-bind: / -- /bin/true. The earlier shell
fixture uses / / -- /bin/true; pe_isolated_run.c uses paired source and
destination paths and execv("/usr/bin/bwrap", ...).

Fix the missing destination and use the same fixed executable.
Retain the required root smoke probe, then compare the narrower
production-shaped namespace and mount configuration with harmless true.
Record bounded sanitized stderr, return code, timeout and launch error.
Both must succeed; return 77 on any failure. No changes to the launcher,
sandbox, namespace, SELinux, host policy or PE worker. The actual
installed-layout fixture still runs all of its original assertions.
The narrow probe is not a replacement for the real runner; it cannot
validate optional GPU, profile or broker grants.

make check-m7-app-lifecycle runs five argument/error tests before real PE.
Local compile and physical acceptance not claimed until exact SHA evidence.
No new dependency.
