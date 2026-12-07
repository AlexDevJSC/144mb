# M7.5.8 — Lifecycle private SDL handoff

Base: 0669564ee1d27d38e0b0e68ff7a412dc891e38f3. Fedora issue #239 comment 7480126611 (2026-12-07 11:10 UTC):
build and isolated external PE fixtures succeed with the offline provider,
but session ('run', 'seed') fails with exit 2 and
NTSDL25 untrusted or mismatched private provider.

Static diagnosis: M7.5.7 Make exports LD_LIBRARY_PATH for /home/lab.
The lifecycle fixture replaces the entire environment for isolated temporary
HOME and XDG directories. This drops the build-local SDL search path.
ntnative-session, ntnative-open and installer_environment preserve their
incoming environment. The native launcher correctly rejects the resulting
provider mismatch; its admission checks must not be changed.

Scope: only the lifecycle QA handoff. Make passes an explicit flag when
the offline lab provider is selected. The fixture derives the one fixed
path from its resolved build directory, checks non-symlink directory/file,
owner and mode, and passes only that library search path into its fresh
host process environment. No ambient LD_PRELOAD or arbitrary library
search path is forwarded. Existing offline preparation checksums and
native descriptor/identity checks remain unchanged. No production launcher,
MSI, SDL patch, sandbox flags, agent, or system dependencies changed.

Acceptance:
- Existing preflight tests plus private-provider unit tests: normal mode,
  exact private path, missing file, writable files/directories, symlinks,
  missing/mixed host/worker evidence.
- make -j2 check-m7-app-lifecycle on the exact candidate SHA in Lab 1.0.
  Each real session/installer operation must show the expected build-local
  host provider and private worker provider; original exit, file hash,
  rollback, backup and restore checks remain intact. Missing evidence fails.
- Full Fedora profile still required; report later failures separately.
  No claim of physical GPU/audio or full compatibility.

Local environment: Linux x86_64 6.18.64, Python 3.13.5. Full checkout
unavailable (DNS) and MinGW-w64 unavailable; full PE tests must run in
CI/Fedora. No new dependencies or licenses.
