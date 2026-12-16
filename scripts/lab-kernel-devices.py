#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Fixed FUSE/NTSYNC admission observations; no device creation or policy changes."""
import errno
import json
import os
from pathlib import Path
import stat

DEVICES = {"fuse": os.O_RDWR, "ntsync": os.O_RDONLY}
BLOCKED = {errno.ENOENT, errno.ENODEV, errno.ENXIO, errno.EACCES, errno.EPERM}


def registered_misc(name):
    """Match the exact kernel misc registration, not a namespace UID."""
    try:
        lines = Path("/proc/misc").read_text().splitlines()
        values = [fields[0] for line in lines if len(fields := line.split()) == 2
                  and fields[1] == name]
        if len(values) != 1 or not values[0].isascii() or not values[0].isdecimal():
            return None
        minor = int(values[0])
        return (10, minor) if 0 <= minor <= 1048575 else None
    except (OSError, UnicodeError, ValueError):
        return None


def inspect(name):
    flags = DEVICES[name]
    path = "/dev/" + name
    result = {"name": name, "node": "UNKNOWN", "sysfs": "UNKNOWN", "open": "NOT_TESTED"}
    try:
        # A visible sysfs registration is not proof of a usable node.
        raw = Path("/sys/class/misc", name, "dev").read_text().strip()
        major, minor = (int(x) for x in raw.split(":"))
        if min(major, minor) < 0:
            raise ValueError("negative device")
        result["sysfs"] = f"{major}:{minor}"
    except FileNotFoundError:
        result["sysfs"] = "NOT_VISIBLE"
    except (OSError, ValueError):
        result["sysfs"] = "UNREADABLE"
    try:
        node = os.lstat(path)
        result["uid"] = node.st_uid
        result["gid"] = getattr(node, "st_gid", None)
        if not stat.S_ISCHR(node.st_mode):
            result["node"] = "REJECTED_TYPE_OR_OWNER"
            return result
        identity = (os.major(node.st_rdev), os.minor(node.st_rdev))
        result["node"] = f"{identity[0]}:{identity[1]}"
        if result["sysfs"] not in ("UNKNOWN", "NOT_VISIBLE", "UNREADABLE", result["node"]):
            result["node"] = "REJECTED_SYSFS_MISMATCH"
            return result
        # sysfs or exact misc registration is required, even for root-owned
        # nodes. A service marker alone cannot establish identity.
        registration = registered_misc(name)
        if registration is not None and registration != identity:
            result["node"] = "REJECTED_MISC_MISMATCH"
            return result
        if registration is None and result["sysfs"] != result["node"]:
            result["node"] = "REJECTED_UNVERIFIED_REGISTRATION"
            return result
        fd = os.open(path, flags | os.O_CLOEXEC | os.O_NOFOLLOW)
        try:
            actual = os.fstat(fd)
            if (not stat.S_ISCHR(actual.st_mode)
                    or actual.st_rdev != node.st_rdev or actual.st_uid != node.st_uid):
                result["open"] = "REJECTED_IDENTITY"
            else:
                result["open"] = "OK"
        finally:
            os.close(fd)
    except OSError as error:
        code = errno.errorcode.get(error.errno, "UNKNOWN")
        result["open"] = ("BLOCKED_" if error.errno in BLOCKED else "ERROR_") + code
        if result["node"] == "UNKNOWN":
            result["node"] = code
    return result


def kernel_listing(path, name, column):
    """Report only fixed names; never print raw kernel listings."""
    try:
        lines = Path(path).read_text().splitlines()
    except (OSError, UnicodeError):
        return "UNAVAILABLE"
    for line in lines:
        fields = line.split()
        if len(fields) > column and fields[column] == name:
            return "LISTED"
    return "NOT_LISTED"


def visibility(result):
    name = result["name"]
    misc = kernel_listing("/proc/misc", name, 1)
    module = kernel_listing("/proc/modules", name, 0)
    # Built-in drivers need not appear in /proc/modules. Absence from
    # filtered proc/sys views is not proof of absence on the host.
    registered = misc == "LISTED" or result["sysfs"] not in (
        "UNKNOWN", "NOT_VISIBLE", "UNREADABLE")
    if result["open"] == "OK":
        conclusion = "OPEN_OK_NOT_ACCEPTANCE"
    elif result["node"] == "ENOENT":
        if registered:
            conclusion = "REGISTERED_NODE_MISSING"
        elif result["service"] == "PRESENT":
            conclusion = "SERVICE_REPORTED_PRESENT_NODE_MISSING"
        elif module == "LISTED":
            conclusion = "MODULE_LISTED_REGISTRATION_UNCONFIRMED"
        else:
            conclusion = "HOST_OBSERVATION_REQUIRED"
    elif result["open"] in ("BLOCKED_EACCES", "BLOCKED_EPERM"):
        conclusion = "ACCESS_DENIED"
    else:
        conclusion = "OTHER_OR_UNCONFIRMED"
    return {"proc_misc": misc, "proc_modules": module, "visibility": conclusion}


def main():
    for name in DEVICES:
        result = inspect(name)
        result["service"] = os.environ.get("NTLAB_DEVICE_SERVICE_" + name.upper(), "NOT_OBSERVED")
        # Only the locally patched agent sets this marker; it is diagnostic,
        # not authorization or proof that a host device is actually usable.
        if result["service"] not in ("PRESENT", "ABSENT", "REJECTED", "NOT_OBSERVED"):
            result["service"] = "INVALID_MARKER"
        result.update(visibility(result))
        print("M7513_DEVICE " + json.dumps(result, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
