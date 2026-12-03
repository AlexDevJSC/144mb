# M7.3 — Registry differential extension

Source: the normal NT-Windows-Probe 1.1 log, build 26300 AMD64,
SHA256 ab1f4f97686b90279cea679bc3a699e22ea8ffb1882c8c5f9ec0566420087a54.
Selected 188 original rows: 128 string reads, 8 string size queries,
40 DWORD mask combinations, 12 binary mask combinations. Verified
all selected original rows against the pinned fixture reference by
canonical sorted-key JSON lines with exact integer values, FNV-1a64
bd036ed81b479c9c. No user paths or credentials in this subset.

Run: make check-pe-registry-differential.
The controlled PE performs the same writes, queries, masks, capacities,
sentinels, cleanup and buffer hashing as the original Windows probe.
The comparator compares actual outputs, not the existing assertion result.
All 64-bit FNV values are written as decimal JSON integers. Python
preserves the full integer precision.

Coverage: 188 of 326 Probe 1.1 cases; together with the existing 13 of
88 mutex cases, 201 of 414 accumulated cases have an emitter (48.55%).
This is coverage, not measured parity. No missing case is credited.
Against the full original Probe 1.1 log, the other 138 cases remain
UNTESTED. The current gate requires exact parity for the selected 188.
Windows and Linux may disagree: investigate differences rather than
altering the reference or weakening the comparator.

The new fixture uses the existing runtime and Windows ABI, no external
Wine/Proton and no change to registry implementation or security.

## P0 loader repair
The original Fedora run of 0a2a976 stopped at unresolved RegDeleteKeyW.
RegDeleteKeyW/A now remove a closed empty HKCU leaf through the existing
FS4 RemoveDirectory gate; no second registry authority. Local handle
admission and deletion share registry_lock. A nonempty leaf, subkeys,
open target handles, HKLM, path traversal and remote FS4 are denied.
Windows deletion of populated keys and deleted-but-open handle lifetime
are NOT implemented; cross-process path-only handles need a durable
identity and lifetime design. This subset suffices for cleanup of the
controlled 188-case fixture, which deletes its values first.
Native regression covers creation, removal, recreation, missing key,
value preservation on denial and rights. Actual Windows parity of
RegDeleteKey is not yet asserted beyond the supported empty cleanup.
