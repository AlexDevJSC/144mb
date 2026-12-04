# Model 7.5.1 — wheel fault isolation
Base: M7.5 head 00aacd057b0d, CI 4/4, Fedora physical lab comment
7408223322: application PASS, desktop fails first WM_MOUSEWHEEL peek
(line 417), audio-input exit 2. The exact same desktop test passes CI.
No production behavior fix is asserted until evidence identifies the cause.

Three independent host fixture processes (make check-wheel-diagnostics):
- coordinates: SDL native origin, actual cursor and fixed signed points,
  ClientToScreen / ScreenToClient roundtrip, invalid handle and overflow.
- raw: direct existing raw input function, removed / ordinary / NOLEGACY /
  removed, flags and signed payload verified from real GetRawInputData.
- queue: real SDL_PushEvent then first PeekMessageW, both axes, normal /
  flipped, ordinary / NOLEGACY / removal. Compare signed wheel and packed
  screen coordinates. No pre-first-peek polling or retry. A later retry
  is diagnostic only; cannot turn FAIL into PASS.

Host-only owner-thread trace on the existing SDL translation and queue:
target event IDs, received delta, enabled/popup, raw suppression,
coordinate attempts and results, enqueue, poll count/empty, queue overflow.
No guest API, no new authority, no access grant, no injection in production.
The original test remains mandatory and prints detailed trace on failure;
all three independent probes run even if original fails. No sleep-based
workaround or forced PASS. Dialog and PE gates remain mandatory.
SDL versions and selected backend logged. No personal input recorded:
tracing activated by synthetic native fixtures only.

Interpretation:
- matched=0, pending=1: inspect SDL polling cycle / sentinel; a retry
  showing the same event would strengthen evidence of deferred delivery.
- matched>0, suppressed=1 outside NOLEGACY: inspect Raw Input state.
- attempted=1, converted=0: inspect position/coordinate error.
- converted=1, enqueued=0 or overflow=1: inspect queue limits.
- enqueued=1 with no matching peek: inspect filtering and queue handling.

Commands: make check-wheel-diagnostics; make check-desktop;
make -j2 check check-pe; make check-pe-import.
No local build claimed; exact SHA CI and Fedora acceptance required.
Windows oracle optional after isolating SDL-specific fault: real focused
window, synthetic SendInput vertical/horizontal, normal raw registration
and NOLEGACY, record WM_MOUSEWHEEL/WM_MOUSEHWHEEL/WM_INPUT and signed
screen position. No Windows installation necessary for this first step.
