#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Observe FUSE admission in the current namespace; never change host policy."""
import errno
import json
import os
from pathlib import Path
import shutil
import stat
import sys

BLOCKED = {errno.ENOENT, errno.ENODEV, errno.ENXIO, errno.EACCES, errno.EPERM}


def device_status():
    try:
        info = os.stat("/dev/fuse")
        if not stat.S_ISCHR(info.st_mode):
            return 1, "DEVICE_NOT_CHARACTER"
        fd = os.open("/dev/fuse", os.O_RDWR | os.O_CLOEXEC)
        try:
            actual = os.fstat(fd)
            if not stat.S_ISCHR(actual.st_mode) or actual.st_rdev != info.st_rdev:
                return 1, "DEVICE_IDENTITY_CHANGED"
        finally:
            os.close(fd)
    except OSError as error:
        return (77 if error.errno in BLOCKED else 1,
                "DEVICE_" + errno.errorcode.get(error.errno, "UNKNOWN"))
    return 0, "DEVICE_OPEN_OK"


def helper_status():
    path = shutil.which("fusermount3")
    if path:
        return 0, "HELPER_PATH_OK"
    # If PATH alone is incomplete, a normal distribution-installed helper
    # can be selected by the caller using its fixed system directory.
    for name in ("/usr/bin/fusermount3", "/bin/fusermount3"):
        try:
            info = os.stat(name)
            if (stat.S_ISREG(info.st_mode) and info.st_uid == 0
                    and not info.st_mode & 0o022 and os.access(name, os.X_OK)):
                return 0, "HELPER_SYSTEM_PATH"
        except FileNotFoundError:
            continue
        except OSError as error:
            return 1, "HELPER_" + errno.errorcode.get(error.errno, "UNKNOWN")
    return 77, "HELPER_MISSING_OR_NOT_EXECUTABLE"


def mount_policy():
    """Read-only facts; these cannot establish which security layer denied mount."""
    result = {"no_new_privs": None, "seccomp": None, "cap_sys_admin": None,
              "helper_setuid": None, "helper_uid": None, "helper_nosuid": None,
              "helper_trusted": None}
    try:
        for line in Path("/proc/self/status").read_text().splitlines():
            key, _, value = line.partition(":")
            if key == "NoNewPrivs":
                result["no_new_privs"] = int(value.strip())
            elif key == "Seccomp":
                result["seccomp"] = int(value.strip())
            elif key == "CapEff":
                result["cap_sys_admin"] = bool(int(value.strip(), 16) & (1 << 21))
    except (OSError, ValueError):
        pass
    helper = shutil.which("fusermount3") or "/usr/bin/fusermount3"
    try:
        info = os.stat(helper)
        result["helper_uid"] = info.st_uid
        result["helper_setuid"] = bool(info.st_mode & stat.S_ISUID)
        result["helper_trusted"] = (stat.S_ISREG(info.st_mode) and info.st_uid == 0
                                    and not info.st_mode & 0o022)
        result["helper_nosuid"] = bool(os.statvfs(helper).f_flag & os.ST_NOSUID)
    except OSError:
        pass
    return result


def main():
    device, device_reason = device_status()
    helper, helper_reason = helper_status()
    print(f"M7512_FUSE_PREFLIGHT device={device_reason} helper={helper_reason} euid={os.geteuid()}")
    # Separate reasons remain visible even if both prerequisites are absent.
    if 1 in (device, helper):
        return 1
    if 77 in (device, helper):
        return 77
    return 0


if __name__ == "__main__":
    if sys.argv[1:] == ["--mount-policy"]:
        print("M7518_FUSE_POLICY " + json.dumps(mount_policy(), sort_keys=True))
    else:
        sys.exit(main())
