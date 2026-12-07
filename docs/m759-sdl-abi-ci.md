# M7.5.9 — Fedora SDL ABI CI integration

Base 75af8468cf02fbfb43382c5f365527c3a3684c89 (merged M7.5.8). Evidence: Issue #239 comment
7482161236, Fedora full 2026-12-07 12:33:59 UTC: lifecycle and seven
desktop probes passed with private NTSDL. M752 CI run 47820547897,
Fedora job 146633630653, instead ran the original system SDL alone;
the ordinary and ASan/UBSan probes each reported 20 wheel assertions.

Scope: the M752 Fedora standalone workflow only. Preserve the existing
C fixture and Ubuntu sanitizer jobs. Reuse M7.5.7's verified offline
source bundle and exact patch, no new upstream or changes to SDL,
runtime, sandbox, kernel, MSI, tokens, or the M754 full runtime gate.

Each mode builds an independent executable (plain, ASan/UBSan), runs
the system control, then runs the identical binary against the private
corrected provider. Require exact resolved SDL library (ldd), all eight
distinct test cases, offscreen driver, coherent exit code and summary.
For the system control only, accept either a real PASS (upstream may
fix the defect) or exit 1 plus a complete nonzero failure summary whose
assertions match the observed watch/peek/poll wheel discrepancies.
Crashes, timeouts, missing cases, setup failures, unrelated assertions,
sanitizer reports and private-provider failures remain hard failures.
Print M759_RESULT and M759_SUMMARY; never describe the original defect
as a passing ABI test. Verify the system SDL path and SHA256 unchanged.

ASan/UBSan instrument the test executable, not the prebuilt system SDL
or the private SDL library, which uses the existing offline recipe.
They do not establish memory safety of external libraries. No hardware
or full Fedora certification is implied. Other M754 omissions and token
differential remain outside this increment.

Local validation: Linux x86_64 6.18.64, Python 3.13.5, five synthetic
unit tests PASS, including 13 invalid log/exit subcases, wrong-provider
rejection and environment isolation; py_compile PASS. Local DNS cannot
resolve github.com, SDL development packages and MinGW are unavailable.
Real C/SDL probes and full repository tests require CI/Fedora.
