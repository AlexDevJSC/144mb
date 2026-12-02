# M7.3 — NT-Windows-Probe 1.1, build 26300

Source: two schema-2 JSONL logs, 2026-12-02 08:45:17Z (limited token,
elevation=0, type=3, integrity RID=8192) and 08:45:27Z (full token,
elevation=1, type=2, integrity RID=12288). AMD64, page 4096,
allocation granularity 65536. 326 observed cases each, no errors or skips.
320 ordered cases equal, six differing cases all security-related.
OBSERVED means collected, not that Linux passed or every API succeeded.

Raw SHA256 normal: ab1f4f97686b90279cea679bc3a699e22ea8ffb1882c8c5f9ec0566420087a54
Raw SHA256 elevated: e862d4897f546c0930d49d9f7b2a1b09147badd0ec817482663af0f05fa23acf

Counts per run: registry 215, memory 29, security 20, file 15, loader 9,
graphics 9, sync 7, network 7, audio 5, IOCP 3, exceptions 2, desktop 2,
objects 1, threads 1, components 1.

## Implemented changes in this PR
- Plain REG_SZ accepts missing final terminator, canonicalized in existing
  UTF-8 hive, still rejects embedded NUL. No claim for malformed strings,
  odd byte counts, empty unterminated strings, EXPAND_SZ or MULTI_SZ.
- "NTProbe", with/without NUL, A/W: QueryValueEx size-only/short/success
  reports 8/16. GetValue size-only and short report 9/18 but success
  accepts 8/16 and reports 8/16; short reads leave sentinel unchanged.
  Plain REG_SZ only, not expanded REG_EXPAND_SZ.
- Binary masks 24 and 72: size 3 and 4 accepted for both, size 8 returns
  1629 for mask 24 and succeeds for mask 72. Mask 8 succeeds; mask 2
  returns 1630. Fitting payload copied even on both errors. Generalization
  to maximum 4/8 is a hypothesis pending other binary sizes.
- Native and PE fixtures exercise 128 string reads, 8 size-only calls,
  12 binary mask reads, payload and guards. Older tests expecting
  unterminated REG_SZ rejection and 4-byte binary QWORD rejection
  intentionally updated because directly contradicted by Windows.
- Existing DWORD mask semantics confirmed: incompatible 1630 even short;
  zero-on-failure zeros exactly supplied capacity; fitting payload copied
  otherwise. No modifications to host privilege policy.

## New observed contracts, not claimed implemented
Security: HKLM\\SOFTWARE query access succeeds in both tokens; opening
for KEY_SET_VALUE returns 5 vs 0. No write was performed. SeRestorePrivilege
and SeTakeOwnershipPrivilege present disabled only in elevated run;
SeImpersonatePrivilege and SeCreateGlobalPrivilege present enabled only
in elevated run. SeChangeNotifyPrivilege enabled in both; SeDebugPrivilege,
SeBackupPrivilege, SeSecurityPrivilege absent in both observed tokens.
These are not universal Windows defaults. DACL tests identical: allow
Everyone mask 1 grants 1, rejects 2 and 3; empty DACL rejects all three;
deny mask 2 followed by allow mask 3 grants 1, rejects 2 and 3. AccessCheck
itself succeeds even when access decision is false. No host root escalation.

Registry notification: asynchronous arm success, initial wait 258,
write succeeds and event signals; reset => 258, rearm/delete => signal.
Transaction: create disposition 1, write/query 42 inside, rollback succeeds,
open after rollback returns 2. Notification and transactions need real
cross-process lifetime/isolation and are not implemented by this batch.

IOCP: timeout returns false, error 258, null OVERLAPPED; manual packet
bytes=17,key=4660, matching pointer. File write submits pending (997),
completion success, bytes=5,key=22136, matching pointer. Immediate vs
pending file completion may vary; assert completion not exact timing.
Socket receive pending 997; datagram completes with bytes=5,key=17185,
matching pointer, payload A..E. CancelIoEx succeeds on pending receive,
dequeue false/error 995, bytes=0, same key and pointer. Existing
synchronous Winsock rejects OVERLAPPED: real cancellation and socket
lifetime integration required, no fake completion.

Loader: eight system DLLs load and resolve sampled exports; missing
export 127; second LoadLibrary same module and releasing one reference
does not invalidate export. VEH called with argument 42, removal succeeds;
SEH caught and resumed. Desktop hidden 64x32 client, matching process
and thread, destroy succeeds. Screen size 1366x768 is host-dependent.
COM MTA 0 then 1; STA after MTA 0x80010106.

Graphics: factory success, hardware and software adapter observed,
enumeration ends 0x887a0002. D3D11 hardware and WARP feature level 0xb000,
device/context and buffer creation succeed; D3D12 device at minimum
0xb000 succeeds. Adapter ids, VRAM and counts must not be hardcoded.
Audio: enumerator, default render endpoint and client success; mix format
extensible, stereo 48000 Hz 32 bits, block align 8, 384000 bytes/s.
Device periods 10ms and 3ms; shared initialization and buffer query
succeed, 1056 frames. Hardware-dependent values not universal constants.

Validation: new PR HEAD CI and Fedora execution required. The Windows
logs validate probe execution only. Do not treat source comparisons or
new fixtures as passing runtime tests. Prior HEAD workflow was cancelled.
