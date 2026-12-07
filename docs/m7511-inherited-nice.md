# M7.5.11 — inherited Linux nice in priority fixtures

Base ddebc6590012eb0db2160c22fd68be50e4e9f7b2 (M7.5.10 merged).
Physical Fedora issue #239 comment 7492417044: two entire priority
fixtures omitted because initial nice was not zero. The runtime already
captures the real inherited nice in scheduler_origin_locked; NORMAL
is relative to that origin. The test expectations, not the service's
priority policy, need updating.

Single-thread fixture verifies NORMAL, rights, realtime/invalid class,
BELOW_NORMAL (+4), IDLE (+10), NT base, actual kernel nice and exact
relative worker priority (+2). Out-of-range requests must be explicitly
rejected and preserve state; there is no clamping. Reverse multi-TID
transition is verified if the host permits it, otherwise class and
actual nice must remain unchanged. Foreign PID/handle checks preserved.
Multithread fixture always executes its owned worker and validates
both TIDs and class after success or denial. Positive rollback-capable
transition remains genuinely omitted if unavailable; required positive
mode still fails if it cannot run. No host capabilities, limits,
service settings, production runtime or PE fixture changed.

Add check-process-priority-inherited to check with disposable processes
at inherited nice +10 and +19, covering both normal representable and
out-of-range cases. The original check still exercises the native
initial priority. nice increments are relative to the invoking process.
This does not certify positive multi-TID scheduling on an unprivileged
host. Physical reports may still include positive-transition omissions,
plus FUSE, NTSYNC, dynamic boost and CPU groups. Do not equate fewer
omissions with full scheduler parity.

Validation required on exact candidate: CI Build and test and Fedora
full. Inspect M7511_CLASS and M7511_MULTITHREAD, original failure paths,
and actual kernel assertions. No local real build claimed.
No new dependencies or licenses.
