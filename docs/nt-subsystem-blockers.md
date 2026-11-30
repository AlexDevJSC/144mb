# Bottles dependencies: subsystem work, phase 4

Original MIT code. No Wine, ReactOS or proprietary binary imported.

## NT-Registry (first guest write contract)

New exports: RegCreateKeyExW, RegSetValueExW, RegDeleteValueW,
RegEnumKeyExW, RegEnumValueW. Existing RegOpenKeyExW admits read/write
bits for HKCU only and validates path components. HKLM stays read-only
until token/privilege policy exists. No parent-handle escalation. Uses the
existing directory hive (`.sz`, `.dword`, `.bin`); UTF-16 SZ must be NUL
terminated with no embedded NUL, DWORD exactly 4 bytes, binary max 64 KiB.
Values are published by unique temporary guest file, flush, close and
MoveFileExW, using the existing filesystem APIs, not a second backing store.
Delete uses DeleteFileW; enumeration uses FindFirst/NextFileW and skips
non-hive artifacts. Index order is unspecified and unstable under changes.
Same-type replacements are supported; type transitions fail explicitly
(ERROR_NOT_SUPPORTED). A pinned key directory flock coordinates cooperating readers/writers across
processes. Host provisioning must remain offline. The separate suffix format
does not support crash-atomic type changes, arbitrary external writers, or
preservation of an old inode ACL on replacement.
Remote storage registry access returns NOT_SUPPORTED rather than reading a
scratch hive or bypassing the FS4 broker. No registry-specific security
DACLs, ANSI variants, transactions, notifications, key deletion or WOW64
separation. Wine Version 2 registry conversion is implemented for explicit
key-prefix selections, SZ/DWORD/BINARY, emitting the existing TOML rules.
Unsupported selected data fails closed; no automatic conversion or apply.
`ntnative-registry convert-wine ~/.wine/user.reg --hive HKCU --key-prefix 'Software\Demo'`.

## Loader ownership

A declared built-in module is reserved as a whole even when a backend is
unavailable or an individual export is missing; unknown symbols do not
silently mix a PE DLL with the native provider. The existing native-only
profile rule remains in effect for other modules. This is a prerequisite
for explicit whole-module provider selection, not an external-first override.

## Still open (do not mark integral)

- FS4 snapshots: quiesce through storage authority, capture hardlink groups,
  ADS, descriptors and metadata; restore to a fresh namespace with new inode
  identity mapping and validated WAL; verify two identities, denial and crash
  recovery. Ordinary snapshots remain separate.
- Registry: atomic single-value typed records and cross-process authority,
  key lifetimes/access tokens, transactions and Wine conversion. Need a
  migration plan for host provisioning and legacy hives before changing format.
- COM: preserve WIC built-in, implement class factory activation with
  registered in-process DLLs, guest-call boundary validation and lifetime;
  then COM apartments/marshalling and self-registration. No host dlopen of PE.
- Installers: MSI database/sequence engine, scoped registry and file actions,
  rollback, EXE installer ABI coverage; test generated installers first.
- Graphics: a single DXGI authority, supported loader contract for DXVK and
  VKD3D-Proton PE providers, Vulkan/Wayland presentation and explicit device
  access, resize/device loss, real AMD validation. No blanket GPU/host grants.
- Loader: explicit versioned whole-module provider policy, recursive
  dependency selection, dynamic and static parity, trust/ABI tests.

Validation: Python converter 2 tests PASS locally; C mutation include compiled
with strict flags against stub declarations (syntax only, not runtime test).
`make check-nt-registry-mutation`, `make check-pe-dll-graph`,
`make -j2 check check-pe` in CI. Full local checkout unavailable (DNS),
MinGW not installed. No claim of complete subsystem compatibility.

## COM native class factory and explicit EXE installation

The existing WIC native provider now exports CoGetClassObject and implements
IUnknown/IClassFactory with refcount, CreateInstance and LockServer accounting.
The existing WIC PE fixture now exercises actual class factory activation.
Other CLSIDs, external COM activation/registration, RPC, apartment/marshalling
remain unsupported. No external DLL is executed via unreviewed host callbacks.

ntnative-provision install-exe ID --file setup.exe --sha256 HASH
--offline-confirm [--argument=...] stages a single regular AMD64 PE32+ EXE
up to 512 MiB in a private temporary directory, validates the SHA256 and
header, verifies declared profile dependencies, then invokes ntnative-open
with the same app ID and optional installed runtime pin. No shell, external
grants, automatic downloads, MSI or fallback to Wine. Args literal, timeout
one hour, returns launcher status. Only a single EXE (no sidecar files).
Same-UID processes and untracked direct launches remain outside the
cooperative offline lock contract. Successful exit is not proof of installation;
requires runtime API coverage and explicit post-install testing.
Two local Python tests pass (synthetic PE admission and argv, not actual
installer execution). COM fixture and full build remain CI validation.
