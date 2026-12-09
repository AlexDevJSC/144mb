# M7.5.15 — strict physical device acceptance and local Lab upgrade

Base: bf70cdda198edc8370ebe6b2dea233463c38b4b1 (merged #272).
Observed report: https://github.com/AlexDevJSC/144mb/issues/239#issuecomment-7531798620
(8 December 2026): core PASS, full INCOMPLETE, both device nodes ENOENT,
service NOT_OBSERVED, five omissions, strict Windows security 19/20.

## Correction

The locally generated agent now binds only root-owned character nodes
with the exact major/minor pair previously checked against host sysfs.
The permitted names are fixed (fuse and ntsync), never read from a
repository request. An absent, changed or unexpected node is not bound.
The identity is pinned at preparation: if it changes after a reboot,
prepare and review a new candidate. No privilege, device, module,
SELinux, or service modification occurs during preparation.

The existing full-profile dedicated devices phase now runs two strict
independent gates; FUSE sets NT_DOS83_REQUIRE_PHYSICAL=1 and NTSYNC uses
check-nt-kernel-event-required. Both run even if one fails. Nonroot only.
The shared acceptance markers are checked literally, with no SKIP or
BLOCKED, and zero exit is necessary but not sufficient. The bounded
M7515_DEVICE_ACCEPTANCE records include missing markers and independent
exit codes. FUSE requires control mount, provider, real operations,
locking, Landlock, Bubblewrap and cleanup; NTSYNC requires real
CREATE_EVENT plus event/semaphore/mutex/WaitAll contract. This is
observed device-phase evidence, not proof of global Fedora acceptance.
The normal isolated regression remains unchanged and may still report
its device omissions: do not relabel it as full PASS.

## Apply on the laptop (owner-controlled, after review)

From a clean checkout of the reviewed revision, as a normal user:

    ls -l /dev/fuse /dev/ntsync
    cat /sys/class/misc/fuse/dev /sys/class/misc/ntsync/dev
    systemctl show ntnative-lab -p PrivateDevices -p DevicePolicy -p DeviceAllow -p NoNewPrivileges
    python3 scripts/prepare-lab-device-upgrade.py --enable fuse --enable ntsync --output ./lab-device-candidate

If a node is absent, investigate its kernel availability on the host;
do not infer a missing module from a sandbox log. A single available
device can be prepared on its own; the other gate must remain unverified.
Review the generated agent diff and systemd drop-in as described in
docs/m7513-device-admission.md. Local administrator approval, root-owned
backups and installation are required; never run repository tests as
root or install unreviewed output. The original source anchors must
match exactly; an already patched or different agent is intentionally
rejected. No automatic self-update or remotely requested permissions.
If FUSE cannot mount under the retained sandbox restrictions, use the
same strict target in a separately reviewed ordinary local QA session;
do not disable confinement to force a result.

After installing and restarting the reviewed agent, request full for
the exact accepted SHA through the existing lab protocol. Record both
M7515_DEVICE_ACCEPTANCE lines and the exact issue report. A strict device
phase nonzero exit is not an ordinary core regression. An OBSERVED
result must still be tied to the correct environment and commit.

## Other blockers

- Scheduler: existing check-scheduler-positive-required must run with
  pre-existing reversible priority permissions, as a nonroot dedicated
  QA identity. No CAP_SYS_NICE or RLIMIT_NICE changes from the repo.
- Physical multigroup needs a host with >64 allowed CPUs and >=2
  groups; a synthetic fixture is not equivalent.
- Security 19/20 is a separate implementation task for authenticated
  UAC split tokens and Windows differential evidence, not solved here.

No new third-party dependencies or runtime ABI changes. Tests are
synthetic policy/marker tests, not real device or mount validation.
