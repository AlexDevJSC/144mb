# M7.3 — Windows differential observations (2026-12-02)

Source: two NT-Windows-Probe 1.0 schema-1 JSONL runs on Windows 10.0 build
26300 AMD64, 4096-byte pages, 65536-byte allocation granularity.
UTC 08:17:37 and 08:17:51. User reports one elevated and one not elevated;
the header contains no token-elevation field, so neither file can be
assigned to a privilege context independently.

Each file contains 84 cases, zero probe errors/skips, and 84 observations.
All 84 ordered case objects and summaries are identical; only header UTC
differs. OBSERVED is not a Linux PASS and failing API calls can be expected.
Some registry/network records use numeric status rather than the string
OBSERVED; treat that numeric field as the API result, not a harness failure.

Raw SHA-256:
- 081737: a9d02bd3d520b6b5896406746e417a320ad0b1d8817cd7936263c4ad2eb88d83
- 081751: ece7401f30e594b89ef6f975131f82ad6c9aafd8b4fba0f6a7dea6a0b2e0072e
Canonical ordered case-array SHA-256 (Python json.dumps sort_keys=True,
separators=(',',':'), UTF-8):
b4aa249101a6e9dcd31a5b27cc453f2fff75724a81c46fcacdfad6cdd05726f9

## Observed contracts and disposition

### Memory (29)

- Reserve sizes 0,1,4095,4096,4097,8193 -> 0,4096,4096,4096,8192,12288.
  Size 0 returns 0xc000000d; other requests return 0 and MEM_RESERVE (8192).
- Commit in fresh 16384-byte reservations, offsets 0,1,4095,4096,4097
  crossed with lengths 1,2,4096,4097: returned base is floor(offset/4096)
  * 4096 and returned size is ceil((offset%4096+length)/4096)*4096.
  All 20 return 0, MEM_COMMIT (4096), PAGE_READWRITE (4), query region
  size equal to the returned size, and release status 0.
- Protect: offset/size 4096/4096, PAGE_READONLY (2), succeeds with previous
  protection 4.
- Decommit offset 4095 length 2: returned offset 0, size 8192; first two
  pages become MEM_RESERVE; third remains MEM_COMMIT.
- Section: 4096-byte view, observed endpoints 42 and 99.
- Extended existing native PE fixture for reserve/commit matrix and
  third-page preservation. Existing protect/section tests are not claimed
  to be exact reproductions of the external probe.

### Synchronization (7), objects (1), threads (1)

- Events: before set, initial=false -> WAIT_TIMEOUT (258), initial=true
  -> WAIT_OBJECT_0. After set, first wait succeeds; second wait succeeds
  for manual reset, times out for auto reset. After reset, wait times out.
- WaitAll on one signaled auto-reset event times out without consuming it;
  WaitAny then succeeds. With both signaled, WaitAll succeeds and consumes
  both, and subsequent WaitAny times out.
- Semaphore initial=1,max=2: first wait 0, second 258; release 2 succeeds,
  previous=0; additional release fails 298; two waits succeed then timeout.
- Recursive mutex: two waits and two releases succeed; extra release fails
  288. Duplicate event survives original handle close.
- TLS: initial NULL, parent value remains set across worker execution,
  worker exits 42, wait and exit-code query succeed.
- Added event/wait/semaphore/mutex/duplicate regression to core objects
  PE fixture; exact TLS probe still to be reproduced.

### Registry (25)

- Creation disposition 1. DWORD query-size type=4,size=4.
- Query buffer capacities 0..3: error 234, required size 4, sentinels A5
  unchanged. Capacities 4..8: success, size 4, first byte 42, outer
  sentinel unchanged.
- Get-value mask 16 -> success, DWORD 42; mask 2 -> 1630 but DWORD 42
  still copied; mask 0x20000002 -> 1630, output zero; mask 65535 -> success.
- Before this change runtime get_value copied only after mask validation.
  Fix is intentionally scoped to the observed fitting REG_DWORD with
  ERROR_UNSUPPORTED_TYPE, plus existing zero-on-failure behavior.
  Native and PE tests exercise output, size, type and guard, W/A.
- REG_SZ get capacities 0,4,8,12 report error 234 and size 18, no sentinel
  change; capacity 16 returns success and size 16, first byte 78, last 0.
  Query enumeration reports string data size 16. Exact probe source and
  additional cases (capacity 14/15/17/18, terminated vs not terminated,
  ANSI vs Unicode) are needed before changing string size calculation.
- Enumeration indexes 0 and 1 return name length 6, types 4 and 1,
  data sizes 4 and 16; index 2 returns 259. Deleted value query returns 2,
  cleanup succeeds. Ordering of arbitrary values is not inferred.

### File (15)

First handle GENERIC_READ|GENERIC_WRITE; second shares read+write.
Observed second-open success matrix (read/write/both):
- First share 0: no/no/no
- First share READ: yes/no/no
- First share WRITE: no/yes/no
- First share READ|WRITE: yes/yes/yes
All denied cases ERROR_SHARING_VIOLATION (32). Overlapping byte range
lock fails 33. Delete while open with share READ only fails 32. File
and temporary directory cleanup succeed. No ACL, remote FS, security
token or delete-sharing generalization from this matrix.

### Network (5)

- Empty nonblocking receive: SOCKET_ERROR (encoded 4294967295), 10035.
- Empty poll: ready=0, revents=0. After sending 5 bytes: ready=1, revents=256.
- Scatter receive: status=0, 5 bytes, flags=0; bytes 0,1,2,4 are 42,43,44,46.
- UDP truncation 5->2: SOCKET_ERROR, 10040, done=2, flags=0, bytes 65/66.
  Existing sendmsg/recvmsg path already sets count/flags before returning
  WSAEMSGSIZE; expanded PE fixture verifies exact 5->2 case, contents,
  guard, readiness and consumed datagram. No IOCP/overlapped claim.

### COM (1)

MTA initialize: S_OK; second call: S_FALSE; STA after MTA:
RPC_E_CHANGED_MODE (0x80010106). Exact differential PE case pending.

## Validation boundary

Run existing native registry mutation test and the PE make targets
check-pe-registry-values, check-pe-winsock2, check-pe-native-core,
check-pe-core-objects on the exact new SHA, then full regression/Fedora.
A PR/commit is not evidence that these ran or passed. GPU, audio, loader,
IOCP, registry notifications/transactions, privilege enforcement and the
separate OpenSSL regression are outside this batch. The independent
Windows probe remains separate; no alternate runtime or external engine
is introduced. No privileged behavior or cross-build equivalence is
inferred from the matching logs.
