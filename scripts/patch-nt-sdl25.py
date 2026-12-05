#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Apply the M7.5.4 wheel fix to the pinned, unmodified Zlib SDL source."""
from pathlib import Path
import sys

def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: patch-nt-sdl25.py SOURCE_DIRECTORY")
    source = Path(sys.argv[1])
    path = source / "src/sdl2_compat.c"
    old = """        event3->wheel.x = (float)event2->wheel.x;
        event3->wheel.y = (float)event2->wheel.y;
"""
    new = old + """        /* NT Native Linux M7.5.4: preserve the SDL2 integer wheel ABI. */
        event3->wheel.integer_x = event2->wheel.x;
        event3->wheel.integer_y = event2->wheel.y;
"""
    text = path.read_text()
    if text.count(old) != 1 or new in text:
        raise SystemExit("unexpected/already modified upstream wheel converter")
    path.write_text(text.replace(old, new))
    print("NTSDL25 applied integer wheel conversion fix")

if __name__ == "__main__":
    main()
