# Model 7.4.1 — native MSI data path

The Fedora lab maps the system owner to overflow UID 65534. The installed
launcher is outside this repository; its current control protocol cannot
transfer authenticated file descriptors. UIDM parent translations alone
cannot attest an inode owner. Do not waive root ownership, infer trust
from read-only mounts or treat a Windows SID as a host credential.

Instead NT-Application now reads the already SHA256-staged MSI database
using an in-process, bounded native CFB/MSI reader. No external executable
is admitted for this path, and the previous system-provider admission
function remains strict. Existing metadata, path, CAB, hashes, unsupported
table, offline confirmation and publication checks are unchanged.

Supported reader: flat MSI CFB v3/v4, FAT/DIFAT/mini FAT chains, short
two-byte string references and ASCII/1252/UTF-8 pools, column-major tables,
16/32-bit MSI integers and named embedded streams. Nested storages,
unsupported encodings, malformed or shared chains, orphan directory
entries and unlisted table streams fail closed. No general MSI engine,
custom action execution, transforms or full Windows Installer registration.

Independent deterministic fixture writer generates real CFB/MSI from the
existing synthetic IDTs and cabinet, rather than copying pinned fixtures.
The native engine is checked against both CI-pinned and newly generated
bytes. CI also cross-checks the native writer against distribution msiinfo.
The original msibuild diagnostic is retained; its SIGSEGV is a separate
external tool defect or environment interaction, not claimed fixed.

Fedora acceptance must confirm the new SHA; no GPU/audio validation or
pre-namespace host descriptor attestation is claimed.
