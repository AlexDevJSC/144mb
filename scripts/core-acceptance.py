#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Core acceptance is separate from optional physical feature acceptance."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re
import sys

OMISSION = re.compile(r"^\s*(SKIP(?:PED)?|BLOCKED)(?:[\s:]|$)(.*)$", re.I)
# Exact, reviewed environment-only reasons. Unknown or unexpected messages
# are mandatory blockers; never accept an optional feature's nonzero exit.
RULES = (
    ("fuse", re.compile(r"P2\.3 mounted-FUSE integration \(libfuse3 build dependency unavailable\)")),
    ("fuse", re.compile(r"P2\.3 mounted-FUSE integration \((?:M7512_FUSE_PREFLIGHT device=(?:DEVICE_(?:ENOENT|ENODEV|ENXIO|EACCES|EPERM)|DEVICE_OPEN_OK) helper=(?:HELPER_PATH_OK|HELPER_SYSTEM_PATH|HELPER_MISSING_OR_NOT_EXECUTABLE) euid=\d+|independent control mount permission denied)\)")),
    ("fuse", re.compile(r"P2\.3 (?:Landlock ABI validation \(kernel restriction\)|strong Landlock isolation \(kernel Landlock ABI < 3\)|Bubblewrap confinement \((?:user/mount namespaces denied|helper unavailable)\))")),
    ("ntsync", re.compile(r"NTSYNC unavailable: (?:No such file or directory|Permission denied|Operation not permitted|No such device|Function not implemented|Inappropriate ioctl for device)|NTSYNC admission blocked: (?:No such file or directory|Permission denied|Operation not permitted|No such device|No such device or address)|NTSYNC build UAPI unavailable")),
    ("scheduler", re.compile(r"positive boost: unprivileged or not opted in|positive multithread priority transition: (?:host cannot safely restore nice|inherited nice leaves no representable \+4 target)")),
    ("topology", re.compile(r"process group inheritance: host has one allowed Linux CPU group")),
)


def classify(lines, command_exit=0):
    optional = Counter()
    required = Counter()
    for raw in lines:
        match = OMISSION.match(raw.rstrip("\r\n"))
        if not match:
            continue
        detail = match[2].strip()
        category = next((name for name, pattern in RULES
                         if match[1].upper() != "BLOCKED" and pattern.fullmatch(detail)), None)
        if category == "fuse" and "device=DEVICE_OPEN_OK" in detail and "helper=HELPER_MISSING_OR_NOT_EXECUTABLE" not in detail:
            category = None
        if category:
            optional[category] += 1
        else:
            required[detail[:240]] += 1
    return {"core": "FAIL" if command_exit else "INCOMPLETE" if required else "PASS",
            "extensions": "NOT_FULLY_TESTED" if optional else "NO_EXPLICIT_OMISSIONS",
            "optional_omissions": dict(optional), "required_omissions": sum(required.values()),
            "required_details": dict(list(sorted(required.items()))[:12]),
            "command_exit": command_exit}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("command_exit", type=int)
    args = parser.parse_args()
    with args.log.open(encoding="utf-8", errors="replace") as log:
        result = classify(log, args.command_exit)
    print("M7514_CORE " + json.dumps(result, sort_keys=True))
    return 0 if result["core"] == "PASS" else 1


if __name__ == "__main__":
    sys.exit(main())
