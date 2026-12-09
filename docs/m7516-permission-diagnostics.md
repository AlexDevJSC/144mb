# M7.5.16 — Permission diagnostics and synthetic-output isolation

Base: 8e41893d822549f0d8bd5236e17e4f19484b3b61 (#273 merged).
Fedora observation: https://github.com/AlexDevJSC/144mb/issues/239#issuecomment-7543621680
(2026-12-09 07:23:27 UTC): six omissions, one mandatory
BLOCKED M7515 device acceptance requires a nonroot identity, core INCOMPLETE,
FUSE euid 971. The original issue is not proof of an actual root process.

## Reproduced cause and correction

On Linux 6.18.64 x86_64, Python 3.13.5, reconstructed exact M7.5.15
gate (Git blob 0d6ae9ddaa50b93750ca6a526903400206596a39) and unit suite
(cca7dd3582d80459fc70d53bce848ce379ecc1eb) were run as unprivileged nobody.
All six tests succeeded, but the suite printed synthetic device acceptance
records and a raw BLOCKED root message. The unchanged classifier
(5dfe9badafd77e290f3a03e3c8cc8603f060aaeb) classified that unit log alone
as core INCOMPLETE with one mandatory omission. This reproduces the precise
reported false-blocker mechanism without requiring actual root.

Capture simulated gate stdout within the tests and assert the expected
messages and return codes without emitting them into the outer regression.
A subprocess test enforces that this suite produces no live gate markers.
The real gate retains the same mandatory BLOCKED line and exit 2, logs
real/effective UID classes, and refuses either real or effective UID zero.
No relaxation of the classifier or physical acceptance criteria.

## Permission matrix

The standard check-lab-device-diagnostics target now runs the diagnostic
under the existing Lab identity. M7516_PERMISSIONS records UID classes,
CAP_SYS_NICE/CAP_SYS_ADMIN presence, NoNewPrivs, Seccomp, RLIMIT_NICE,
effective nice, allowed CPU count/group count, fixed device-node/sysfs
visibility and the outcome of an isolated priority probe. The reporter
retains the snapshot at the end of the regression report. Scope names are
labels, not authenticated evidence of physical hardware.

The nonroot priority probe starts a disposable child. That child may
decrease its own priority by one and attempt to restore it; it never
changes the parent or another process, never grants itself capabilities,
and exits even when restoration is denied. Root is read-only and never
runs a privileged priority mutation. There is no automatic sudo,
service configuration change, module loading, device binding or SELinux
change. Device visibility is not an ioctl or real mount acceptance.

For a reviewed checkout, compare these read-only/contained observations:

    python3 scripts/lab-permissions.py --scope host
    nice -n 19 python3 scripts/lab-permissions.py --scope local-test
    python3 tests/test_lab_permissions.py
    python3 tests/test_lab_device_acceptance.py

An administrator may compare the same diagnostic in an already authorized
root session; do not run the runtime or repository builds as root.
The normal Fedora Lab automatically runs the regression diagnostic.
Compare host and sandbox snapshots from the exact same revision.
ROOT_READ_ONLY, RESTORE_DENIED, NO_RANGE, CHANGE_DENIED and REVERSIBLE
describe the probe only, not the NT scheduler's positive test.

## Local verification and outstanding work

Matching Git blobs:
- lab-permissions.py 65f91bbf1cd8558b1e1e85c5f65c2dfc7602bcfb
- run-lab-device-acceptance.py 438d148e2a05329a56a64d1296a857406834ed78
- test_lab_permissions.py 6fc2e16d19f6a13777ee86b7506c3aa586a4ff2c
- test_lab_device_acceptance.py b2be86de5c238e29c8c009f350ac221d8dbf4bb1
- report-lab-omissions.py f29820584b04ba813ca8e1116fc61975becf9922

py_compile PASS. Seven permission tests PASS separately as root,
unprivileged nobody and nobody with nice=19 (21 executions).
Six gate tests PASS as root and nobody (12 executions). These suites include
mocked permissions and subprocess checks, not physical runtime acceptance.
Exact old/new test output classified INCOMPLETE/PASS respectively.
Actual root gate invocation with /bin/false as the make argument returned
2 before launching the build, and the unchanged classifier retained the
mandatory omission. Actual nonroot probe: nice 0->1, restore EACCES,
RLIMIT_NICE [0,0], CAP_SYS_NICE false. At nice 19: NO_RANGE. Actual root:
ROOT_READ_ONLY, no priority mutation. Positive reversal is only synthetic
in this local environment. A real diagnostic record survived the report
parser without manufacturing a scheduler or device PASS.

Full repository checkout unavailable (DNS), so no local full build.
CI, exact Fedora full result, host-side diagnostic, positive scheduler,
FUSE mount, NTSYNC ioctl, physical multigroup and strict UAC 19/20 remain
pending. No third-party dependency or runtime ABI changes.
