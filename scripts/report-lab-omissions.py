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

# Exact success evidence; a zero exit alone or a synthetic group fixture
# never proves a real device or topology. Keep these records bounded.
EVIDENCE = {
    "fuse": (
        "M7512_FUSE_CONTROL PASS real mount and read",
        "M7512_FUSE_PROVIDER PASS real mount",
        "PASS P2.3 real FUSE rename, create, xattr isolation, symlink denial and concurrent Linux writers",
        "PASS mounted marked-file read cache bypass and OFD byte-lock enforcement",
        "PASS P2.3 Landlock denies backing writes/truncate/rename/unlink/hardlink and closes inherited FDs",
        "PASS P2.3 Bubblewrap writable-view confinement",
        "M7512_FUSE_CLEANUP PASS unmounted",
    ),
    "ntsync": (
        "M7514_NTSYNC admitted device and real CREATE_EVENT",
        "PASS NTSYNC events, semaphore count/overflow, mutex recursion/abandonment and atomic WaitAll",
    ),
    "scheduler_boost": (
        "PASS dynamic priority: real Linux nice wake boost, Win32 base query and autonomous decay",
    ),
    "scheduler_multithread": (
        "PASS multithread class scheduling, verified rollback safety and guest observation",
        "PASS M7515 reversible two-TID priority transition",
    ),
    "multigroup_physical_contract": (
        "PASS multigroup process policy: inherited secondary group denied, restored and committed",
    ),
    "multigroup_synthetic": (
        "PASS M7514 synthetic multigroup inheritance, denial and commit (NOT physical)",
    ),
}
POSITIVE_PRIORITY = re.compile(r"^PASS privileged multithread priority transition (-?\d+)->(-?\d+)$")


def evidence_summary(seen, omissions, exit_code):
    out = {}
    relevant = {
        "fuse": ("P2.3 ",),
        "ntsync": ("NTSYNC ",),
        "scheduler_boost": ("positive boost:",),
        "scheduler_multithread": ("positive multithread priority transition:",),
        "multigroup_physical_contract": ("process group inheritance:",),
        "multigroup_synthetic": (),
    }
    for name, markers in EVIDENCE.items():
        required = set(markers)
        if name == "scheduler_multithread":
            required.add("priority_positive")
        found = len(required & seen)
        skipped = any(detail.startswith(relevant[name])
                      for _, detail in omissions)
        if exit_code:
            status = "UNVERIFIED_COMMAND_FAILURE"
        elif skipped:
            status = "INCOMPLETE"
        elif found == len(required):
            status = "OBSERVED"
        elif found:
            status = "PARTIAL_EVIDENCE"
        else:
            status = "NOT_OBSERVED"
        out[name] = {"status": status, "markers": found, "required": len(required)}
    return out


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
    permissions = {}
    core_lines = []
    seen = set()
    known = {marker for group in EVIDENCE.values() for marker in group}
    def observe():
        for raw in lines:
            line = raw.rstrip("\r\n")
            if line in known:
                seen.add(line)
            priority = POSITIVE_PRIORITY.fullmatch(line)
            if priority and -20 <= int(priority[1]) <= 15 and int(priority[2]) == int(priority[1]) + 4:
                seen.add("priority_positive")
            if raw.startswith("M7513_DEVICE ") and len(raw) <= 1024:
                try:
                    value = json.loads(raw[len("M7513_DEVICE "):])
                except (ValueError, TypeError):
                    value = None
                if isinstance(value, dict) and value.get("name") in ("fuse", "ntsync"):
                    devices[value["name"]] = {key: str(value.get(key, "UNKNOWN"))[:80]
                                               for key in ("name", "node", "sysfs", "open", "service")}
                    for key in ("uid", "gid"):
                        field = value.get(key)
                        devices[value["name"]][key] = field if type(field) is int and 0 <= field <= 4294967295 else None
                    # Only fixed diagnostic enums; never treat them as physical PASS.
                    for key in ("proc_misc", "proc_modules"):
                        field = value.get(key)
                        devices[value["name"]][key] = field if field in (
                            "LISTED", "NOT_LISTED", "UNAVAILABLE") else "NOT_OBSERVED"
                    field = value.get("visibility")
                    devices[value["name"]]["visibility"] = field if field in (
                        "OPEN_OK_NOT_ACCEPTANCE", "REGISTERED_NODE_MISSING",
                        "SERVICE_REPORTED_PRESENT_NODE_MISSING",
                        "MODULE_LISTED_REGISTRATION_UNCONFIRMED",
                        "HOST_OBSERVATION_REQUIRED", "ACCESS_DENIED",
                        "OTHER_OR_UNCONFIRMED") else "NOT_OBSERVED"
            if raw.startswith("M7516_PERMISSIONS ") and len(raw) <= 2048:
                try:
                    value = json.loads(raw[len("M7516_PERMISSIONS "):])
                except (ValueError, TypeError):
                    value = None
                if isinstance(value, dict) and value.get("scope") == "regression":
                    # Retain only fixed diagnostic fields, never arbitrary log text.
                    fields = ("uid_class", "euid_class", "uid_matches_euid", "cap_sys_nice",
                              "cap_sys_admin", "no_new_privs", "seccomp", "rlimit_nice",
                              "nice", "allowed_cpus", "cpu_id_groups")
                    permissions.update({key: value.get(key) for key in fields})
                    probe = value.get("priority_probe")
                    if isinstance(probe, dict):
                        permissions["priority_probe"] = {key: probe.get(key) for key in
                            ("status", "initial", "changed", "restored", "errno")}
                    visibility = value.get("devices")
                    if isinstance(visibility, dict):
                        permissions["devices"] = {
                            name: {key: visibility[name].get(key) for key in ("node", "sysfs")}
                            for name in ("fuse", "ntsync") if isinstance(visibility.get(name), dict)}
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
        "physical_evidence": evidence_summary(seen, omissions, command_exit or capture_exit),
        "permission_diagnostics": permissions or "NOT_OBSERVED",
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
