# M7.3 differential measurement

Reference: NT-Core-Diagnostic 1.2, Windows build 26300 AMD64, normal token.
The first controlled PE emits 13 NtQueryMutant cases, including exact
NTSTATUS, LastError, output length and all eight buffer bytes. These 13
rows were selected from the 88-case normal log and are identical in the
elevated log. No host paths, object names or private data are in the
curated reference. It is intentionally not the full original log.
The existing PE loader runs only the build-generated fixture.

Run on Linux:
  make check-pe-mutant-differential

The output directory build/mutant-differential contains raw host stdout
and stderr, Linux schema-2 JSONL, and report.json. It records kernel,
host/fixture hashes and Git revision if available. Compare the candidate
with the user's full normal 1.2-core JSONL offline using:
  python3 tools/nt_differential.py full-windows.jsonl build/mutant-differential/linux.jsonl -o full-report.json

Full reference denominator: 88. Even if all 13 pass, this is only
13/88 = 14.77% confirmed coverage, with 75 UNTESTED. A 13/13 result
against the curated gate must not be described as general compatibility.
The same offline comparator accepts a complete schema-2 Probe 1.1 log
when a corresponding guest emitter is available; none is provided yet.

The candidate declares explicit per-ID occurrence indices, so a subset
does not silently align to a different case. Reference profile (version,
build, token context, architecture), summary and unique case keys are
required. Inputs and outputs are compared exactly; no silent normalization
of hardware-dependent values. No score for malformed logs; unobserved,
skipped, missing and partial cases never contribute to strict percentage.
The score is PASS divided by ALL reference cases, not by executed cases.

Eight unit tests use synthetic observations only. They are not Linux
runtime evidence. CI and Fedora execution of the controlled PE on the
exact revision are required before recording the first real measurement.
No dependency on Wine/Proton or third-party Python packages.
