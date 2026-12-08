#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Bounded end-of-log report, not a substitute for regression acceptance."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re

OMISSION = re.compile(r"^\s*(SKIP(?:PED)?|BLOCKED)(?:[\s:]|$)(.*)$", re.I)
SECURITY = re.compile(r"^M7510_SECURITY standalone=PASS strict=19/20 topology=DEFAULT_vs_LIMITED linked=UNSUPPORTED$")


def collect(lines):
    omissions = Counter()
    security = 0
    for raw in lines:
        line = raw.rstrip("\r\n")
        match = OMISSION.match(line)
        if match:
            kind = "BLOCKED" if match[1].upper() == "BLOCKED" else "SKIP"
            # Retain exact identity within a bounded per-line display.
            message = "".join(c if c.isprintable() else "?" for c in match[2].strip())
            omissions[(kind, message)] += 1
        if SECURITY.fullmatch(line):
            security += 1
    return omissions, security


def emit(lines, command_exit, capture_exit):
    # Retain only the last bounded observation per fixed device; the full
    # regression log can be much larger than the agent's published tail.
    devices = {}
    core_lines = []
    def observe():
        for raw in lines:
            if raw.startswith("M7513_DEVICE ") and len(raw) <= 1024:
                try:
                    value = json.loads(raw[len("M7513_DEVICE "):])
                except (ValueError, TypeError):
                    value = None
                if isinstance(value, dict) and value.get("name") in ("fuse", "ntsync"):
                    devices[value["name"]] = {key: str(value.get(key, "UNKNOWN"))[:80]
                                               for key in ("name", "node", "sysfs", "open", "service")}
            if OMISSION.match(raw):
                core_lines.append(raw)
            yield raw
    omissions, security = collect(observe())
    # The full verdict is unchanged; the core classification is supplemental.
    import importlib.util
    spec = importlib.util.spec_from_file_location("core_acceptance", Path(__file__).with_name("core-acceptance.py"))
    core = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(core)
    result = core.classify(core_lines, command_exit or capture_exit)
    result["scope"] = "observed-regression-phase"
    print("M7514_CORE " + json.dumps(result, sort_keys=True))
    for name in ("fuse", "ntsync"):
        if name in devices:
            print("M7513_DEVICE_SUMMARY " + json.dumps(devices[name], ensure_ascii=True))
    for (kind, message), count in sorted(omissions.items())[:24]:
        print("M7510_OMISSION " + json.dumps(
            {"kind": kind, "detail": message[:240], "count": count,
             "detail_truncated": len(message) > 240}, ensure_ascii=True))
    print("M7510_REGRESSION " + json.dumps({
        "command_exit": command_exit, "capture_exit": capture_exit,
        "omission_lines": sum(omissions.values()), "distinct_omissions": len(omissions),
        "unlisted_distinct": max(0, len(omissions) - 24),
        "standalone_security_policy_reports": security,
        "strict_windows_security": "19/20" if security else "NOT_OBSERVED",
        "status": ("FAIL" if command_exit or capture_exit else
                   "INCOMPLETE" if omissions else "NO_EXPLICIT_OMISSIONS"),
    }, ensure_ascii=True))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("command_exit", type=int)
    parser.add_argument("capture_exit", type=int)
    args = parser.parse_args()
    with args.log.open(encoding="utf-8", errors="replace") as log:
        emit(log, args.command_exit, args.capture_exit)


if __name__ == "__main__":
    main()
