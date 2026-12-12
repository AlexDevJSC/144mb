#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Explicit local nonroot FUSE acceptance of an approved, clean checkout."""
import argparse
import importlib.util
import json
import os
from pathlib import Path
import re
import subprocess
import sys

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location(
    "gate", ROOT / "scripts/run-lab-device-acceptance.py")
gate = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gate)


def git(*args):
    return subprocess.check_output(["git", "-C", str(ROOT), *args], text=True).strip()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sha", required=True, help="locally reviewed exact commit")
    args = parser.parse_args()
    if os.getuid() == 0 or os.geteuid() == 0:
        print("BLOCKED M7518 local FUSE acceptance requires nonroot")
        return 2
    if not re.fullmatch(r"[0-9a-f]{40}", args.sha):
        parser.error("full lowercase commit SHA required")
    if git("rev-parse", "HEAD") != args.sha or git("status", "--porcelain", "--untracked-files=normal"):
        print("BLOCKED M7518 expected a clean checkout of the reviewed SHA")
        return 2
    # Fresh temporary checkout recommended. Reject prior build products to
    # avoid reporting an old executable as evidence for the selected SHA.
    if (ROOT / "build").exists() or (ROOT / "build").is_symlink():
        print("BLOCKED M7518 use a fresh checkout without build artifacts")
        return 2
    os.chdir(ROOT)
    for name in ("MAKEFLAGS", "MFLAGS", "MAKEFILES", "GNUMAKEFLAGS", "BUILD_DIR"):
        os.environ.pop(name, None)
    print("M7518_LOCAL_FUSE_START " + json.dumps(
        {"sha": args.sha, "scope": "local-nonroot-not-sandbox-certification"}), flush=True)
    subprocess.run([sys.executable, "scripts/fuse-preflight.py", "--mount-policy"], check=True)
    result = gate.run_device("fuse", "make")
    print("M7518_LOCAL_FUSE_RESULT " + json.dumps(
        {"sha": args.sha, "scope": "local-nonroot-not-sandbox-certification", **result},
        sort_keys=True))
    return 0 if result["status"] == "OBSERVED" else 1


if __name__ == "__main__":
    sys.exit(main())
