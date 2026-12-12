# M7.5.18 — registered kernel identity and FUSE mount boundary

Base: 32db393979a10d2767b7a23ce70f8bcc5504e094 (PR #275).
Exact physical report: https://github.com/AlexDevJSC/144mb/issues/239#issuecomment-7652153559.
The updated Lab executes the dedicated devices phase. Both service markers
are PRESENT; both kernel misc registrations are LISTED. FUSE preflight
successfully opens the device, but independent libfuse mount control returns
EPERM. NTSYNC opens but the old test rejects fstat owner/type. Physical
markers remain FUSE 0/7 and NTSYNC 0/2.

## NTSYNC correction

The installed Lab still authenticates root-owned character nodes and fixed
major/minor outside Bubblewrap. Inside a user namespace, st_uid is not
a global identity. The runtime and test now verify the open descriptor
against the exact kernel NTSYNC misc registration (major 10 and dynamic
minor from procfs /proc/misc). Reject wrong device type, wrong major/minor,
missing or duplicate registration and non-procfs listings. No environment
marker grants access. O_NOFOLLOW, existing kernel permissions, CLOEXEC and
actual CREATE_EVENT/WaitAll/event/semaphore/mutex tests remain unchanged.
The diagnostic reports observed UID/GID and distinguishes node identity
from open and ioctl success. The test checks a mapped owner and negative
identity cases without requiring hardware. This does not yet prove the
observed owner is 65534 or physical ioctl success.

## FUSE correction path and limits

The independent mount control failed before the NT provider ran. Do not
change NT-FS4, treat EPERM as PASS, add CAP_SYS_ADMIN to the agent, disable
NoNewPrivileges, or run downloaded builds as root. The strict phase now
records effective CAP_SYS_ADMIN, NoNewPrivs, Seccomp and helper owner,
setuid and nosuid mount flags on control denial. These are observations,
not a definitive attribution of the EPERM source.

A separate local, explicitly authorized nonroot acceptance path can run
the original seven physical checks, including independent control, actual
NT mount, Landlock, Bubblewrap confinement, and cleanup. Use a fresh,
clean checkout of the reviewed exact commit on the actual Fedora host,
not a nested sandbox, with its normal distro helper. Example:

    python3 scripts/run-fuse-host-acceptance.py --sha <reviewed-full-sha>

The wrapper checks the SHA, refuses root and stale build artifacts, invokes
only the fixed FUSE gate, and requires all seven exact markers, zero exit
and no omissions. Its scope is local-nonroot, not authenticated host
provenance and not full Lab acceptance. The local operator may publish
the bounded log to #239 after review. The current agent cannot run this
new host path automatically without a separate locally reviewed upgrade.
If host control succeeds but the isolated control fails, keep their
evidence separate. If the host also fails, inspect the host helper and
security policy before modifying runtime or granting any permissions.

No agent, device policy, SELinux, systemd, module, or capability change
in this release. No physical PASS claimed. Full regression criteria
remain unchanged. CI and exact-SHA Fedora execution required.

Local focused check: reconstructed C identity helpers and synthetic fixture
compiled with GCC 14.2, C17, -Wall -Wextra -Wpedantic -Werror and UBSan on
Linux 6.18.64; synthetic contract and real /dev/null rejection passed.
Full repository clone unavailable due to DNS; this is not a full build or
byte-for-byte checkout validation. No real device mount/ioctl tested here.
