# M7.5.12 — FUSE mount admission and real control

Base b74338a872303d97ad0eabe84e25529e0ff4fb5c (M7.5.11 merged). Fedora #239 comment 7493425811:
P2.3 mounted-FUSE skipped because /dev/fuse or fusermount3 was
unavailable. The old combined condition cannot determine which.
Offline callback/metadata tests are not evidence of a mounted filesystem.

This candidate diagnoses the device and helper independently in the
actual QA namespace, opens /dev/fuse O_RDWR|O_CLOEXEC and checks device
identity, closes the descriptor, and prints both results. A missing PATH
entry can be recovered using a trusted distribution helper in /usr/bin
or /bin; no installation, permissions, device creation or host policy
changes. Expected missing device/access denial is a genuine omission;
unexpected errno/type/identity is failure. If prerequisites are available,
build and mount an independent minimal read-only FUSE3 filesystem, read
a fixed sentinel, and unmount. Only explicit helper permission denial
after an exited control process is classified as a mount restriction.
Other control failures, unexpected mount type or startup timeout fail.
After the independent control passes, NT-FS4 mount failure is a failure,
not an environment skip. All original mounted alias, lock, xattr,
concurrent mutation and confinement assertions remain mandatory.
Cleanup unmounts and refuses recursive deletion if a mount remains.
Strict physical mode also rejects missing/denied Bubblewrap.
No changes to production runtime, SELinux, Landlock, Bubblewrap,
service, kernel, device permissions or third-party source.

Acceptance: nine synthetic preflight tests, CI full, exact Fedora
full report including M7512_FUSE_PREFLIGHT. If available, require
M7512_FUSE_CONTROL, M7512_FUSE_PROVIDER, original mounted assertions,
and M7512_FUSE_CLEANUP. Missing device/helper or denied independent
control remains INCOMPLETE; a hidden device cannot be repaired from
inside the current sandbox. If needed, separately design a narrowly
authorized host-side test after the actual evidence. No physical PASS
claimed. No local real build/mount claimed; no new dependencies/licenses.
