# M7.5.13 — device admission across the two Lab boundaries

Base c5061abbfcabea0ff0ee637683cf966dc99b9ed5, M7.5.12 merged. Physical report #239 7493740906:
FUSE DEVICE_ENOENT, HELPER_PATH_OK; NTSYNC ENOENT. Original Lab 1.0
installer (2026-12-01) uses systemd PrivateDevices=yes and Bubblewrap
--dev /dev, --cap-drop ALL, --clearenv, no external network. Those two
private device namespaces explain why a normal host device would be
invisible, but the live installed configuration and host nodes are not
yet verified. The agent is installed outside the Git repository and does
not auto-update itself.

## Existing agent: automatic diagnosis

Full regression now reports node type/owner, sysfs registration if visible,
actual O_RDWR FUSE / O_RDONLY NTSYNC open, identity check, and errno. The
bounded regression summary preserves both observations. Missing sysfs
inside the sandbox is NOT evidence that a module is absent on the host.
No device access is automatically expanded.

## Opt-in local upgrade (not applied by checkout)

The owner must obtain a reviewed checkout and run as a normal user:

    python3 scripts/prepare-lab-device-upgrade.py --enable fuse --enable ntsync --output ./lab-device-candidate

Enable one device alone if the other does not exist. This preparation
checks root-owned real character nodes against sysfs, checks the installed
agent's ownership, mode and exact original anchors, and emits two files.
It never installs, loads modules, edits permissions, restarts services or
reads tokens. If any condition differs it refuses. Review the agent diff
and systemd drop-in before installing. Preserve a local root-owned backup
of agent.py and existing service configuration; do not overwrite unrelated
drop-ins. The administrator, from a trusted local session, can install the
reviewed agent at /usr/local/lib/ntnative-lab/agent.py and the reviewed
90-ntnative-devices.conf in /etc/systemd/system/ntnative-lab.service.d/,
then daemon-reload and restart. Remove only this new drop-in and restore
the backup to roll back. Never run repository tests as root.

The drop-in keeps PrivateDevices=yes, NoNewPrivileges=yes, DevicePolicy=closed
and adds only fixed selected BindPaths and DeviceAllow rw (no mknod).
Existing service policy must be reviewed for conflicting broader grants.
The agent adds a separate full-profile devices phase with an exact fixed
make target; only that phase gets --dev-bind of the locally selected,
root-owned character nodes. No whole /dev, GPU, disks, network, capabilities,
SELinux changes, or remote request-controlled path. Older revisions
without the new script skip the extra phase. The regular regression still
retains its real omissions; a separate device PASS is additional evidence,
not an automatic full PASS. NTSYNC uses actual kernel UAPI tests; FUSE
uses the M7.5.12 independent control and provider smoke. Either may remain
blocked by mount/user namespaces, DAC, SELinux, or NoNewPrivileges;
do not weaken them to obtain a PASS. A separately reviewed host-side
nonroot FUSE acceptance may be required.

Validation: seven synthetic unit tests plus static syntax checks; CI and
exact Fedora report required. No local physical device or service change
claimed. No new dependencies or licenses.
