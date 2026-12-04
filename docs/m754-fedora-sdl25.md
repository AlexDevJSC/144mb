# M7.5.4 — Fedora NT-SDL 2.5 acceptance candidate

Base main 3a6994c58b2008b63a9aa9891eebbafe35085ab4. Issue #239
comment 7422659936: full failed on desktop, with standalone, original and
queue failing while coordinates, raw, dialog and PE passed. PR #261 was
merged to its feature base, not main; corrected 45ae72b has no CI evidence.

Reuse sdl2-compat 2.32.74 (Zlib license), upstream
https://github.com/libsdl-org/sdl2-compat/tree/e4df8a55f20da762290a78c2bbe8f8d89d01486a
and SDL3 system library (Zlib). Original license stays with upstream source.
Build in a private temporary directory; no system install, no privileges,
no changes to host security or guest credentials. SDL3 >=3.2.12 headers
required for integer wheel fields. The patch initializes integer_x/y in
Event2to3 from the SDL2 event, matching Event3to2's readers. Original tests
and acceptance thresholds remain untouched.

Commands on Fedora with build dependencies installed:
- bash -n scripts/check-nt-sdl25.sh
- bash scripts/check-nt-sdl25.sh
- bash scripts/check-nt-sdl25.sh --runtime

Acceptance: system and pristine pinned provider reproduce semantic failure;
private corrected provider yields M752_RESULT standalone PASS failures=0.
The test refuses setup failures as evidence. Each selected SDL-linked ELF
fixture must resolve the corrected library, including the native PE host.
Then run desktop (all seven original cases), audio and FluidSynth, XInput,
DirectInput, WinMM, WASAPI, XAudio2, X3DAudio, display configuration, WIC,
graphics, platform, check/check-pe/check-pe-import. Log all target statuses;
an explicit SKIP or BLOCKED line is not a PASS. CPU Vulkan and dummy audio
are software acceptance only, not hardware acceptance. A failure during
build or private library admission blocks subsequent gates.

Scope: this is a runtime acceptance harness, not a deployed replacement
provider. The temporary library is only selected in controlled test
processes through LD_LIBRARY_PATH. Ordinary Linux applications are not
changed. The isolated PE launcher clears environment and does not inherit
this test path; isolated runtime/RPM integration needs a fixed trusted
read-only package path visible inside the existing sandbox, with no guest
control or fallback. Do not copy the temporary provider to system locations
or weaken Bubblewrap. Automatic production provider selection, real
Wayland/GPU/audio, and physical Fedora full are subsequent gates. No changes
to Registry, FS4, MSI, ACL, UIDM, or kernel without demonstrated regression.
No claim of full Fedora PASS until exact revision logs and physical
acceptance support it. No local execution claimed.
