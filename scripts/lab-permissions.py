#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Bounded Linux permission diagnostics; never elevate or change host policy."""
import argparse
import errno
import json
import os
from pathlib import Path
import resource
import stat
import subprocess
import sys

PREFIX = "M7516_PERMISSIONS "


def error_name(error):
    return errno.errorcode.get(error.errno, "UNKNOWN")


def priority_child():
    # Only the disposable child's own nice may change. Root is read-only.
    if os.getuid() == 0 or os.geteuid() == 0:
        return {"status": "ROOT_READ_ONLY"}
    try:
        initial = os.getpriority(os.PRIO_PROCESS, 0)
        if initial >= 19:
            return {"status": "NO_RANGE", "initial": initial}
        os.setpriority(os.PRIO_PROCESS, 0, initial + 1)
        changed = os.getpriority(os.PRIO_PROCESS, 0)
        if changed != initial + 1:
            return {"status": "CHANGE_MISMATCH", "initial": initial, "changed": changed}
        try:
            os.setpriority(os.PRIO_PROCESS, 0, initial)
        except OSError as error:
            return {"status": "RESTORE_DENIED", "initial": initial,
                    "changed": changed, "errno": error_name(error)}
        restored = os.getpriority(os.PRIO_PROCESS, 0)
        return {"status": "REVERSIBLE" if restored == initial else "RESTORE_MISMATCH",
                "initial": initial, "changed": changed, "restored": restored}
    except OSError as error:
        return {"status": "CHANGE_DENIED", "errno": error_name(error)}


def probe_priority():
    if os.getuid() == 0 or os.geteuid() == 0:
        return {"status": "ROOT_READ_ONLY"}
    try:
        completed = subprocess.run([sys.executable, str(Path(__file__).resolve()), "--priority-child"],
                                   capture_output=True, text=True, timeout=5, check=True)
        result = json.loads(completed.stdout)
        if not isinstance(result, dict):
            raise ValueError("unexpected child response")
        return result
    except (OSError, ValueError, subprocess.SubprocessError):
        return {"status": "PROBE_UNAVAILABLE"}


def status_fields():
    result = {"cap_sys_nice": None, "cap_sys_admin": None,
              "no_new_privs": None, "seccomp": None}
    try:
        for line in Path("/proc/self/status").read_text().splitlines():
            key, _, value = line.partition(":")
            if key == "CapEff":
                caps = int(value.strip(), 16)
                result["cap_sys_nice"] = bool(caps & (1 << 23))
                result["cap_sys_admin"] = bool(caps & (1 << 21))
            elif key in ("NoNewPrivs", "Seccomp"):
                result[{"NoNewPrivs": "no_new_privs", "Seccomp": "seccomp"}[key]] = int(value)
    except (OSError, ValueError):
        pass
    return result


def device_visibility(name):
    node = "UNKNOWN"
    try:
        info = Path("/dev", name).lstat()
        node = ("ROOT_CHAR" if info.st_uid == 0 else "CHAR_NONROOT_OWNER") if stat.S_ISCHR(info.st_mode) else "REJECTED"
    except OSError as error:
        node = error_name(error)
    try:
        raw = Path("/sys/class/misc", name, "dev").read_text().strip()
        major, minor = (int(part) for part in raw.split(":"))
        registration = "VISIBLE" if min(major, minor) >= 0 else "INVALID"
    except OSError as error:
        registration = error_name(error)
    except ValueError:
        registration = "INVALID"
    return {"node": node, "sysfs": registration}


def snapshot(scope):
    uid, euid = os.getuid(), os.geteuid()
    result = {"scope": scope, "uid_class": "ROOT" if uid == 0 else "NONROOT",
              "euid_class": "ROOT" if euid == 0 else "NONROOT",
              "uid_matches_euid": uid == euid, **status_fields()}
    try:
        soft, hard = resource.getrlimit(resource.RLIMIT_NICE)
        result["rlimit_nice"] = [soft, hard]
        result["nice"] = os.getpriority(os.PRIO_PROCESS, 0)
    except OSError:
        result["rlimit_nice"] = None
        result["nice"] = None
    try:
        cpus = os.sched_getaffinity(0)
        result["allowed_cpus"] = len(cpus)
        result["cpu_id_groups"] = len({cpu // 64 for cpu in cpus})
    except OSError:
        result["allowed_cpus"] = None
        result["cpu_id_groups"] = None
    result["devices"] = {name: device_visibility(name) for name in ("fuse", "ntsync")}
    result["priority_probe"] = probe_priority()
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scope", choices=("regression", "host", "local-test"), default="host")
    parser.add_argument("--priority-child", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.priority_child:
        print(json.dumps(priority_child(), sort_keys=True))
    else:
        print(PREFIX + json.dumps(snapshot(args.scope), sort_keys=True))
    return 0


if __name__ == "__main__":
    sys.exit(main())
