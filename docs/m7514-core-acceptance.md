# M7.5.14 — consolidated core and optional extension acceptance

Base 8608312b895a582f5c64eb1d872b385f2f90f239. Supersedes planned .14–.17 as one candidate.
M7.5.13 Fedora full #239 7494264935: all seven exits zero, six distinct
omissions. Hosted CI run 47904298041: FUSE script parse error on mounted
branch. Correct the missing quote/grep argument and remove the duplicated
180-line suffix; check syntax unconditionally. Keep original mounted
assertions, actual independent FUSE control, and fail-closed cleanup.

## Runtime scope
NT-FileSystem4 remains the owner of Windows file contracts and direct
Linux backing storage; FUSE is an optional POSIX-mediated view, not
required for ordinary PE execution. No removal of FS4, ACL, locks, aliases,
WAL, offline FUSE tests, or physical acceptance. NTSYNC remains optional
acceleration, not a requirement for portable waitable objects. The new
check-runtime-core runs check/check-pe/check-pe-import and classifies only
explicit reviewed device/scheduler/topology availability omissions as
extension limits. Unknown omissions (e.g. PE sandbox or host lease),
BLOCKED, and every nonzero exit remain failures/incomplete. Full Lab and
M754 strict gates are unchanged; supplemental core reports distinguish
scope, not certification or blanket PASS.

## NTSYNC
Separate actual root-owned char-device admission from CREATE_EVENT ioctl;
missing UAPI or device admission can skip optional physical tests, but a
post-admission ioctl failure (including ENOTTY) is a real failure.
Keep peer lifetime, WaitAll, mutex recursion/abandonment and semaphore tests.
Portable runtime check continues running independent of /dev/ntsync.

## Scheduler and CPU
New check-scheduler-positive-required executes real reversible multithread
and boost/decay tests as nonroot, requires preexisting permission and
fails if the positive transition is not exercised. No automatic sudo,
RLIMIT or service mutation. Existing negative/rights tests remain
mandatory. Add real runtime multigroup-inheritance fixture with synthetic
sparse 80 CPUs and per-pthread/TID affinity adapters; use real guest worker,
test secondary inheritance, deny unsafe transition, move child and commit
process policy. No actual affinity changes are sent to the host. This
is explicitly synthetic; physical >64 allowed CPUs still required for
physical acceptance. No claim of exact NT dynamic scheduling parity.

Validation local Linux x86_64 6.18.64, GCC 14.2.0, Python 3.13.5:
- sh -n on the complete fixed FUSE script (matching published Git blob
  713679b87bf7016a0f9406d1f727c66f03aaa296): PASS.
- Four classifier unit tests including unknown omissions and nonzero exit:
  PASS; py_compile PASS. Published classifier blob
  5dfe9badafd77e290f3a03e3c8cc8603f060aaeb.
- Compile the synthetic affinity adapter with C17, -Wall -Wextra
  -Wpedantic -Werror, UBSan and all linker wrappers; standalone real pthread
  harness checks inherited mask, per-thread isolation, invalid CPU denial:
  PASS (adapter blob 85531a57c03d712e2a00f1ca5253e44b8ddcc2fc).
  This is not a full runtime-linked inheritance test.
Exact CI and Fedora required. No local full runtime build claimed. Device agent update and real hardware remain optional/owner
controlled. No production privilege changes, dependencies or licenses.

## M7.5.14 revision — hosted core acceptance
Base dd6fc09c214747a2c7080ceb74f22ae923844865; original workflow 47965062686 job 147136765493:
all targeted SDL/PE gates passed, general check exit 0 with two mandatory
omissions (host lease root; legacy large junction xattr). Physical lab
7502420395: scoped core PASS, full INCOMPLETE (optional omissions).
The hosted workflow explicitly runs --runtime-core as a new nonroot
identity against an exact git archive, clean environment, no checkout
credentials. --runtime retains strict full behavior. The hosted core
scope accepts only the existing exact optional omission policy; unknown
omissions, nonzero exits, missing required host-lease and legacy-xattr
PASS markers fail. Other targeted gates remain strict. Actual 4136-byte
xattr write/read/delete on disposable directories selects /tmp or /dev/shm;
no simulated data or mount capability. The compatibility fixture requires
actual legacy xattr roundtrip and keeps all original assertions. Default
fixture behavior and physical Lab agent remain unchanged. The nonroot
host-lease fixture must run, not skip. No host configuration changes.
Local evidence is recorded separately from CI; mounted FUSE, NTSYNC,
physical multigroup and privileged scheduler remain unverified there.

Local revision evidence (Linux 6.18.64 x86_64, Python 3.13.5):
- Actual selector and its four unit tests run under UID/GID 65534,
  no-new-privs: 4/4 PASS; /tmp ENOSPC, /dev/shm exact 4136-byte write,
  readback and removal PASS. Selector deliberately rejects root.
- py_compile PASS. Exact local Git blob hashes: selector
  887471ffed84b362b84ca3a5d1aeb33a64eec5f2; unit tests
  675ea8283aafa0d7f75e2ae3cc05488eb33ff5ec.
- Full C compatibility fixture, host-session lifecycle and CI integration
  must still execute remotely; do not infer their PASS from the selector.
