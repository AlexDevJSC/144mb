# M7.3 — mutant contract repair, Windows 26300

Baseline main bb89048616457df4cf3de25e398d7bc18559818c.
CI failure was loader admission, not a failed synchronization assertion:
KERNEL32.dll!CreateMutexW unresolved (run 46846521514).
The PE fixture has not been weakened or bypassed.

## Evidence
NT-Core-Diagnostic 1.2, two schema 2 logs, AMD64 Windows 26300.
Normal 2026-12-02T13:04:12Z, elevation=0, type=3, integrity=8192.
Elevated 2026-12-02T13:04:30Z, elevation=1, type=2, integrity=12288.
88 cases each, no errors/skips. 87 identical ordered cases.
Only difference: NtQueryObject name result length 128/130; no proven
privilege dependency. Raw hashes:
- normal 6163943f71363c5e2681c179177e087aea766dd56cd8b730b76ab18dd88357b7
- elevated ad0f4deb8fd178f52bb93430da843d0ac8293308fa84e06ec4097abc3b88c527

Observed contracts:
- Count 1 free, 0 first ownership, -1 second recursive, -2 third.
  NtReleaseMutant reports previous signed count, preserves LastError.
  Non-owner 0xc0000046 / Win32 error 288, previous output unchanged.
- Query class 0, 8 bytes, fields at 0..5; bytes 6..7 unchanged.
  Capacities 0..7 -> 0xc0000004, ReturnLength and buffer unchanged.
  Class 21 -> 0xc0000003; closed handle 0xc0000008; event 0xc0000024.
  Query via SYNCHRONIZE-only handle -> 0xc0000022, no output mutation,
  but that handle can wait and release if the calling thread owns it.
- Exact named alias returns ERROR_ALREADY_EXISTS 183, ignores initial
  owner; case variant creates a distinct mutex. Event collision error 6.
  NtOpenMutant with Win32 Local path -> 0xc000003b, native absolute
  object name obtained via NtQueryObject opens successfully.
- DuplicateHandle shares ownership and recursion, survives original close.
- Foreign thread wait times out (258), release fails (288).
  Owner thread exit -> count 1, abandoned=true; next wait returns 128,
  establishes ownership and clears abandoned; subsequent normal wait 0.
- Mixed mutex/event WaitAll timeout consumes neither; successful WaitAll
  consumes event and acquires mutex atomically.

## Changes
Process-local canonical MUTANT state in existing waitable table, protected
by wait_lock. Host TID ownership, signed recursion count, abandonment
on controlled guest thread finish before the thread becomes signaled.
Same handle duplication, close, access rights and shared atomic wait path
as existing events/semaphores. Native create/open/query/release and Win32
create/open/release W exports; existing PE fixture expanded with query
sentinels, rights, thread ownership, abandonment, named aliases and mixed waits.

## Explicit limitations
Named support uses the existing bounded ASCII local namespace only;
named mutants in cross-process broker mode are rejected, not silently
split into different objects. No global/session NT namespace,
NtQueryObject name support, Unicode folding, A wrappers, mutex
security descriptors, owner-only lifetime after all handles close,
or abnormal host-thread termination support. Exact-size query policy
above 8, generic access mapping, recursion limit and abandoned WaitAll
index beyond observed single-wait are implementation decisions, not
independently verified by these logs. No claim of full equivalence or
physical Fedora success. OpenSSL setup failure is independent.
