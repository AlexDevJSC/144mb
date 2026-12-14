# M7.5.19 — NT-Mount: independent FUSE lifecycle and host acceptance

Base: ceacc0b979af7db8fe1d40f89d87242f769e2519 (#276).
Fedora evidence: https://github.com/AlexDevJSC/144mb/issues/239#issuecomment-7653680635.
NTSYNC strict 2/2; FUSE opens 10:229 but independent mount EPERM.
NoNewPrivs=1, Seccomp=2, CAP_SYS_ADMIN=false, helper setuid=true,
nosuid=true and namespace-visible owner 65534. Exact causal filter unknown.

## Component and acceptance

NT-Mount is a separate, nonroot, single-session supervisor process,
not a privileged IPC server. It takes only the locally approved test
binary, fixed control/provider mode, and a private disposable session
under /tmp. It verifies mount identity using mount ID and type, rejects
preexisting, stacked, nested or unexpected mounts, handles termination,
unmounts before shutting down the daemon, verifies absence afterwards,
and leaves an uncertain tree intact. No sudo, arbitrary mount options,
new capabilities, device policy or automatic agent changes.

The existing strict FUSE smoke now launches the independent control and
NT-FS4 provider through the supervisor. On the host, mounts precede the
existing Bubblewrap consumer; the latter gets a writable mediated view,
checks its actual written data and denies direct backing writes. This
is the existing fixed Linux QA consumer, not yet a production PE/Win32
launcher. The original seven physical acceptance markers, zero exit and
no omissions remain mandatory. In the regular Lab, the supervisor still
inherits Bubblewrap restrictions: it cannot authorize a mount by itself.
Keep host evidence separate from strict in-Lab evidence. NTSYNC unchanged.

## Local host-side service, explicit opt-in

Use a fresh reviewed checkout as a normal user on Fedora, never root.
The standalone host runner can be invoked with:

    python3 scripts/run-fuse-host-acceptance.py --sha "$(git rev-parse HEAD)"

For publication of bounded policy and acceptance records to #239, add
--publish (requires authenticated gh for the local user). It does not send
raw build logs or credentials. The command builds reviewed code outside
the original Lab sandbox, under the local user's authority; use a
dedicated test user and never point it at unreviewed remote requests.
No automatic fetching/checkout or execution of arbitrary GitHub orders.

A user service template is provided in
scripts/systemd/ntnative-mount-lab@.service. For explicit opt-in, place the
fresh reviewed checkout at ~/ntnative-mount-lab/checkout, review the
template, install it under ~/.config/systemd/user, run daemon-reload,
and start ntnative-mount-lab@<reviewed-full-sha>.service. It publishes only
the bounded evidence via gh and retains the local journal. Remove
--publish locally if publication is not wanted. It is not enabled or
installed by repository updates. Fresh checkout without build artifacts
is required for every exact-SHA acceptance; no destructive auto-clean.
Do not start concurrent sessions in the same checkout.

If the host control works, run all seven existing physical checks and
compare with the Lab result. If it fails, inspect the host policy. Do
not disable NoNewPrivileges, SELinux, seccomp or grant CAP_SYS_ADMIN
to the general Lab. Mount cleanup after uncatchable SIGKILL or host
crash is not certified; preserve uncertain directories for review.

## Verified locally

Exact published Git blob 4363ac61a4b26e85a9269684a315d26e91be9150
(supervisor) and 843c7bdb5e75f49c434b98c1ccaa67bd6b6931ae
(unit tests) reconstructed and hash-checked. Python 3.13.5:
10/10 unit tests as root, 10/10 as nobody. Real root CLI rejection
exit 2; real nonroot arbitrary session rejection exit 2; real synthetic
nonroot control child exit 3 preserved with actual /proc/self/mountinfo
and no mount. No /dev/fuse or Bubblewrap available in local environment.
No complete repository build, host mount, actual runtime mount, service
installation, or full regression claimed. CI and physical Fedora
evidence required.
