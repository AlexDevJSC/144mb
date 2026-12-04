# Model 7.5.2 — SDL wheel ABI and event integrity

Base main 2105e4cc (merged M7.5); incorporates M7.5.1 diagnostic tree
f53522ea (PR 259 was merged into the feature branch, not main).
Physical log 7412090001: SDL headers and linked version 2.32.74,
offscreen. Event X=-2 Y=1 expected, delivered X=32764 Y=0 direction=3.
Matched window, no suppression, no overflow. A retry did not deliver
a vertical message. These are symptoms, not proof of an SDL ABI defect.
The earlier Make recipe used single-dollar shell variables on disk, so
the three independent probes never ran correctly.

This increment:
- Replace shell status aggregation with Python subprocess runner. Always
  run standalone, coordinates, raw, queue, and original/dialog/PE tests
  in desktop gate; retain actual nonzero exit/timeout as failure.
- Native C SDL-only test links no NT runtime. Reports header/link version,
  size, alignment, offsetof of SDL_Event/SDL_MouseWheelEvent and real
  symbol-provider basenames via dlsym/dladdr. Eight controlled cases:
  PushEvent vs PeepEvents ADDEVENT, normal/flipped, two repetitions.
  Full zero initialization, precise deltas where available, event watch,
  non-destructive peek and first poll, known initialized output buffer.
  Print defined wheel byte prefix before/after, compare actual contract
  fields (not timestamp, which SDL may legitimately modify).
- Runtime fixture retains original first-peek acceptance and reports
  intended and post-push x/y. Independent queue probe uses explicitly
  zeroed events and prints synthetic bytes. Receive trace shows type,
  which, x/y/direction. Do not log unrelated input or union padding.
- Separate ASan/UBSan builds in Linux CI; standalone test also executed
  inside Fedora container and physical lab check-desktop.
- No production translation workaround yet. No relaxed acceptance.
  If SDL-only diverges, isolate the system library; if it passes and
  runtime differs, inspect initialization, ABI boundary and memory.
  ASan/UBSan do not prove absence of uninitialized reads in external SDL.

Commands:
  make check-sdl-wheel-abi
  make check-wheel-diagnostics
  make check-desktop

No local SDL headers available in authoring container. CI and physical
lab exact revision required; no Windows probe necessary for this boundary.
