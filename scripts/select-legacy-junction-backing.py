#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Choose a real disposable Linux backing with the legacy junction xattr capacity."""
import errno
import os
import sys
import tempfile

# x86-64 legacy struct: 24-byte header plus PATH_MAX (4096) + 16.
SIZE = 4136
KEY = "user.ntnative.junction.v1"
VALUE = bytes(range(256)) * (SIZE // 256) + bytes(range(SIZE % 256))
LIMITS = {errno.ENOSPC, errno.E2BIG, errno.ERANGE, errno.ENOTSUP}


def select(candidates=("/tmp", "/dev/shm")):
    for base in candidates:
        try:
            with tempfile.TemporaryDirectory(prefix="nt-junction-capacity-", dir=base) as path:
                try:
                    os.setxattr(path, KEY, VALUE)
                except OSError as error:
                    if error.errno in LIMITS:
                        print(f"M7514R_XATTR {base} unsupported errno={error.errno}", file=sys.stderr)
                        continue
                    raise
                if os.getxattr(path, KEY) != VALUE:
                    raise RuntimeError("legacy xattr readback mismatch")
                os.removexattr(path, KEY)
                print(f"M7514R_XATTR {base} verified {SIZE} bytes", file=sys.stderr)
                return base
        except FileNotFoundError:
            print(f"M7514R_XATTR {base} unavailable", file=sys.stderr)
    raise RuntimeError("no disposable backing supports the required historical junction xattr")


if __name__ == "__main__":
    if os.geteuid() == 0:
        sys.exit("FAIL legacy junction capacity must be tested as nonroot")
    try:
        print(select())
    except (OSError, RuntimeError) as error:
        sys.exit(f"FAIL legacy junction backing: {error}")
