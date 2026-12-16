#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""NT-Mount: nonroot, single-session FUSE lifecycle supervisor.

The local caller owns the session and has already approved the provider build.
No privilege elevation, remote requests, arbitrary commands or mount paths.
"""
import argparse
import os
from pathlib import Path
import re
import signal
import stat
import subprocess
import sys
import time

TYPES = {"control": "fuse.nt-m7512-control", "provider": "fuse.nt-dos83"}
SESSION = re.compile(r"/tmp/nt-dos83-fuse\.[A-Za-z0-9]+")
HELPER = "/usr/bin/fusermount3"


def mount_entry(path, table):
    """Return exact mount ID/type, None for absent; reject ambiguity."""
    matches = []
    for line in table.splitlines():
        fields = line.split()
        if len(fields) < 10 or "-" not in fields:
            raise ValueError("invalid mountinfo")
        separator = fields.index("-")
        if separator < 6 or separator + 3 >= len(fields):
            raise ValueError("invalid mountinfo separator")
        target = fields[4]
        if target.startswith(str(path) + "/"):
            raise ValueError("unexpected nested mount")
        if target == str(path):
            if not fields[0].isdecimal():
                raise ValueError("invalid mount ID")
            matches.append((int(fields[0]), fields[separator + 1]))
    if len(matches) > 1:
        raise ValueError("ambiguous stacked mount")
    return matches[0] if matches else None


def current_mount(path):
    return mount_entry(path, Path("/proc/self/mountinfo").read_text())


def private_directory(path):
    info = path.lstat()
    if not stat.S_ISDIR(info.st_mode) or info.st_uid != os.geteuid():
        raise ValueError("session path is not a directory owned by caller")
    return info


def session_paths(session, kind):
    if not SESSION.fullmatch(str(session)):
        raise ValueError("expected private /tmp/nt-dos83-fuse session")
    if private_directory(session).st_mode & 0o077:
        raise ValueError("session must be private")
    mountpoint = session / ("control" if kind == "control" else "view")
    if current_mount(mountpoint) is not None:
        raise ValueError("mountpoint already mounted")
    private_directory(mountpoint)
    if any(mountpoint.iterdir()):
        raise ValueError("mountpoint must be empty")
    if kind == "provider":
        private_directory(session / "lower")
        if current_mount(session / "lower") is not None:
            raise ValueError("backing directory already mounted")
    return mountpoint


def command_for(daemon, session, kind, mountpoint):
    if daemon.name != "nt-dos83-fuse" or not daemon.is_absolute():
        raise ValueError("expected absolute nt-dos83-fuse binary path")
    binary = daemon if kind == "provider" else daemon.with_name("fuse-mount-control")
    info = binary.lstat()
    if not stat.S_ISREG(info.st_mode) or not info.st_mode & 0o111:
        raise ValueError("provider must be a regular executable")
    if kind == "control":
        return [str(binary), str(mountpoint)]
    return [str(binary), str(session / "lower"), str(mountpoint), "-f"]


def unmount(path, expected, observed):
    entry = current_mount(path)
    if entry is None:
        return
    if entry[1] != expected or (observed is not None and observed != entry):
        raise ValueError("refusing to unmount unexpected or replaced mount")
    subprocess.run([HELPER, "-u", str(path)], check=True, timeout=10)
    if current_mount(path) is not None:
        raise ValueError("mount remains after unmount")


def stop_child(child):
    if child.poll() is None:
        child.terminate()
        try:
            child.wait(timeout=2)
        except subprocess.TimeoutExpired:
            child.kill()
            child.wait(timeout=2)


def supervise(command, path, expected):
    stopped = False
    observed = None

    def request_stop(signum, frame):
        nonlocal stopped
        stopped = True

    signal.signal(signal.SIGTERM, request_stop)
    signal.signal(signal.SIGINT, request_stop)
    signal.signal(signal.SIGHUP, request_stop)
    child = subprocess.Popen(command)
    status = 1
    try:
        deadline = time.monotonic() + 8
        while not stopped:
            entry = current_mount(path)
            if entry is not None:
                if entry[1] != expected or (observed is not None and entry != observed):
                    raise ValueError("unexpected mount identity")
                observed = entry
            elif observed is not None:
                raise ValueError("mount disappeared unexpectedly")
            code = child.poll()
            if code is not None:
                # Preserve the helper's diagnostic/exit for the independent
                # control; a daemon that exited successfully is not serving.
                status = code if 0 < code < 128 else 1
                break
            if observed is None and time.monotonic() >= deadline:
                raise TimeoutError("mount readiness timeout")
            time.sleep(0.05)
        else:
            status = 0
    except (OSError, ValueError, TimeoutError) as error:
        print("NT-Mount supervisor: " + str(error), file=sys.stderr, flush=True)
    finally:
        try:
            # First unmount, then terminate. On uncertain cleanup leave the
            # session intact; the parent must not delete a mounted view.
            unmount(path, expected, observed)
            stop_child(child)
            if current_mount(path) is not None:
                raise ValueError("mount appeared or remained during child shutdown")
        except (OSError, ValueError, subprocess.SubprocessError) as error:
            print("NT-Mount cleanup failed: " + str(error), file=sys.stderr, flush=True)
            status = 1
    return status


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--session", required=True, type=Path)
    parser.add_argument("--daemon", required=True, type=Path)
    parser.add_argument("--kind", required=True, choices=TYPES)
    args = parser.parse_args()
    if os.getuid() == 0 or os.geteuid() == 0:
        print("NT-Mount refuses root execution", file=sys.stderr)
        return 2
    try:
        path = session_paths(args.session, args.kind)
        command = command_for(args.daemon, args.session, args.kind, path)
        return supervise(command, path, TYPES[args.kind])
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        print("NT-Mount admission failed: " + str(error), file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
