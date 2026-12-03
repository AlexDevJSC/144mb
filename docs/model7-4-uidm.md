# Model 7.4 — UIDM core

UIDM stores a compound identity: namespace-local UID/GID, immediate-parent
UID/GID when known, namespace device/inode when visible, and the existing
synthetic Windows user/group SIDs. It is not a host credential.

- UIDM-01: bidirectional S-1-22-1/2 conversion; no arbitrary domain SID mapping.
- UIDM-02: bounded map parsing, both directions, no overlap or arithmetic wrap.
- UIDM-04/05: shared SID encoder in FS4 ACL engine and peer policy, and
  compound snapshot in guest process tokens. Existing SID bytes and access
  semantics are unchanged. Supplementary groups retain existing peer checks.
- UIDM-03/07: host attestation and MSI provider handoff remain open.
  A proc map is only relative to the immediate parent, not necessarily the
  initial namespace. Even a parent ID of 0 grants no authority.
- UIDM-06/08/09: persistent domain identities, cross-namespace ACL migration,
  host provider provenance and adversarial end-to-end testing remain open.

Example: map "971 0 1" translates local 971 to parent 0. Local 65534
does not map in this example. An inode displayed with overflow UID cannot
be identified by reverse mapping and is still rejected by MSI provider
admission. Do not treat Windows SYSTEM or Administrators as Linux root.

Run: make check-nt-uidm check-nt-acl-engine check-nt-acl-policy
and make check-pe-guest-security. The fast ACL workflow includes UIDM.
No sandbox flags, permissions, MSI checks or privilege policy were changed.
