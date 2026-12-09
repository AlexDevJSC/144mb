#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Strict, independent kernel-device gates; never install or grant access."""
import argparse
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys

spec = importlib.util.spec_from_file_location(
    "report", Path(__file__).with_name("report-lab-omissions.py"))
report = importlib.util.module_from_spec(spec)
spec.loader.exec_module(report)

TARGETS = {"fuse": "check-dos83-fuse", "ntsync": "check-nt-kernel-event-required"}


class Evidence:
    def __init__(self, name):
        self.required = set(report.EVIDENCE[name])
        self.seen = set()
        self.omissions = 0

    def observe(self, line):
        line = line.rstrip("\r\n")
        if line in self.required:
            self.seen.add(line)
        if report.OMISSION.match(line):
            self.omissions += 1

    def result(self, exit_code):
        complete = self.required == self.seen
        if exit_code:
            status = "BLOCKED_OR_FAILED" if self.omissions else "FAIL"
        elif self.omissions or not complete:
            status = "INCOMPLETE"
        else:
            status = "OBSERVED"
        return {"status": status, "exit": exit_code, "omissions": self.omissions,
                "markers": len(self.seen), "required": len(self.required),
                "missing": sorted(self.required - self.seen)}


def run_device(name, make):
    evidence = Evidence(name)
    env = os.environ.copy()
    # Do not let the ordinary permissive FUSE gate swallow a missing mount.
    env["NT_DOS83_REQUIRE_PHYSICAL"] = "1"
    try:
        # Fixed targets, not commands supplied by the lab request. Explicit
        # serial submake avoids relying on inherited jobserver descriptors.
        with subprocess.Popen([make, "-j1", "--no-print-directory", TARGETS[name]],
                              env=env, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, text=True,
                              errors="replace") as proc:
            for line in proc.stdout:
                print(line, end="", flush=True)
                evidence.observe(line)
            code = proc.wait()
    except OSError as error:
        print("FAIL device gate launch: " + type(error).__name__, flush=True)
        code = 125
    return evidence.result(code)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("make")
    args = parser.parse_args()
    uid, euid = os.getuid(), os.geteuid()
    print("M7516_GATE_IDENTITY " + json.dumps({"uid_class": "ROOT" if uid == 0 else "NONROOT",
        "euid_class": "ROOT" if euid == 0 else "NONROOT", "uid_matches_euid": uid == euid}, sort_keys=True))
    if uid == 0 or euid == 0:
        print("BLOCKED M7515 device acceptance requires a nonroot identity")
        return 2
    results = {name: run_device(name, args.make) for name in TARGETS}
    # Both summaries are at the end of the bounded Lab log, even when the
    # first gate failed. OBSERVED describes this execution, not host parity.
    for name, result in results.items():
        print("M7515_DEVICE_ACCEPTANCE " + json.dumps(
            {"device": name, "scope": "strict-device-phase", **result}, sort_keys=True))
    return 0 if all(r["status"] == "OBSERVED" for r in results.values()) else 1


if __name__ == "__main__":
    sys.exit(main())
