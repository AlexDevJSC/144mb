#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Offline FileSystem4 authority capture. Not a guest API or restore tool."""
from contextlib import contextmanager
import argparse
import base64
import fcntl
import hashlib
import io
import json
import os
from pathlib import Path
import secrets
import stat
import sys
import tarfile

MAX_BYTES = 2 * 1024**3
MAX_ENTRIES = 20000
MAX_METADATA = 16 * 1024**2
MAX_DEPTH = 64
DIR_FLAGS = os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW | os.O_CLOEXEC


class SnapshotRefused(ValueError):
    pass


@contextmanager
def namespace_lease(root, exclusive):
    fd = os.open(root, DIR_FLAGS)
    try:
        info = os.fstat(fd)
        if info.st_uid != os.geteuid() or info.st_mode & 0o077:
            raise SnapshotRefused("FS4 backing must be owner-only")
        try:
            fcntl.flock(fd, (fcntl.LOCK_EX if exclusive else fcntl.LOCK_SH) | fcntl.LOCK_NB)
        except BlockingIOError:
            raise SnapshotRefused("FS4 namespace is active or under maintenance") from None
        yield fd
    finally:
        os.close(fd)


def mount_id(fd):
    with open(f"/proc/self/fdinfo/{fd}", encoding="ascii") as stream:
        for line in stream:
            if line.startswith("mnt_id:"):
                return int(line.split()[1])
    raise SnapshotRefused("cannot identify mount")


def identity(info):
    return (info.st_dev, info.st_ino, info.st_mode, info.st_uid, info.st_gid,
            info.st_nlink, info.st_size, info.st_mtime_ns, info.st_ctime_ns)


def attrs(fd):
    values = {}
    total = 0
    for name in sorted(os.listxattr(fd)):
        value = os.getxattr(fd, name)
        total += len(name) + len(value)
        if total > MAX_METADATA:
            raise SnapshotRefused("extended attributes exceed limit")
        values[name] = base64.b64encode(value).decode("ascii")
    return values


class HashReader:
    def __init__(self, stream):
        self.stream = stream
        self.digest = hashlib.sha256()

    def read(self, n):
        data = self.stream.read(n)
        self.digest.update(data)
        return data


class Capture:
    def __init__(self, archive, root_fd):
        self.archive = archive
        self.mount = mount_id(root_fd)
        self.dev = os.fstat(root_fd).st_dev
        self.records = []
        self.objects = {}
        self.bytes = 0
        self.metadata_bytes = 0

    def record(self, fd, path, depth=0):
        before = os.fstat(fd)
        if depth > MAX_DEPTH or len(self.records) >= MAX_ENTRIES:
            raise SnapshotRefused("FS4 capture exceeds tree limits")
        if before.st_dev != self.dev or mount_id(fd) != self.mount:
            raise SnapshotRefused("nested mount refused")
        if before.st_uid != os.geteuid():
            raise SnapshotRefused("foreign backing owner refused")
        metadata = attrs(fd)
        rec = {
            "path": path, "mode": stat.S_IMODE(before.st_mode),
            "uid": before.st_uid, "gid": before.st_gid,
            "device": before.st_dev, "inode": before.st_ino,
            "links": before.st_nlink, "size": before.st_size,
            "atime_ns": before.st_atime_ns, "mtime_ns": before.st_mtime_ns,
            "ctime_ns": before.st_ctime_ns, "xattrs_b64": metadata,
        }
        self.records.append(rec)
        if stat.S_ISDIR(before.st_mode):
            rec["kind"] = "directory"
            names = sorted(os.listdir(fd))
            if len(names) > MAX_ENTRIES:
                raise SnapshotRefused("directory exceeds entry limit")
            for name in names:
                observed = os.stat(name, dir_fd=fd, follow_symlinks=False)
                if not (stat.S_ISDIR(observed.st_mode) or stat.S_ISREG(observed.st_mode)):
                    raise SnapshotRefused("symlink or special file refused")
                flags = DIR_FLAGS if stat.S_ISDIR(observed.st_mode) else (
                    os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK | os.O_CLOEXEC)
                child = os.open(name, flags, dir_fd=fd)
                try:
                    if identity(os.fstat(child)) != identity(observed):
                        raise SnapshotRefused("entry changed during capture")
                    self.record(child, name if not path else path + "/" + name, depth + 1)
                    if identity(os.stat(name, dir_fd=fd, follow_symlinks=False)) != identity(observed):
                        raise SnapshotRefused("entry changed during capture")
                finally:
                    os.close(child)
            if sorted(os.listdir(fd)) != names:
                raise SnapshotRefused("directory changed during capture")
        elif stat.S_ISREG(before.st_mode):
            rec["kind"] = "file"
            key = (before.st_dev, before.st_ino)
            known = self.objects.get(key)
            if known is None:
                self.bytes += before.st_size
                if self.bytes > MAX_BYTES:
                    raise SnapshotRefused("snapshot data exceeds limit")
                name = f"objects/{len(self.objects):08d}"
                item = tarfile.TarInfo(name)
                item.size = before.st_size
                item.mode = 0o600
                with os.fdopen(os.dup(fd), "rb") as stream:
                    reader = HashReader(stream)
                    self.archive.addfile(item, reader)
                known = {"object": name, "sha256": reader.digest.hexdigest(),
                         "identity": identity(before), "seen": 0}
                self.objects[key] = known
            if known["identity"] != identity(before):
                raise SnapshotRefused("hardlink identity changed")
            known["seen"] += 1
            rec["object"] = known["object"]
            rec["sha256"] = known["sha256"]
        else:
            raise SnapshotRefused("unsupported inode type")
        if identity(os.fstat(fd)) != identity(before) or attrs(fd) != metadata:
            raise SnapshotRefused("inode or attributes changed during capture")
        self.metadata_bytes += len(json.dumps(rec, ensure_ascii=True))
        if self.metadata_bytes > MAX_METADATA:
            raise SnapshotRefused("snapshot metadata exceeds limit")

    def finish(self):
        for obj in self.objects.values():
            if obj["seen"] != obj["identity"][5]:
                raise SnapshotRefused("hardlink outside captured namespace")
        manifest = {"schema": 1, "kind": "fs4-offline-capture",
                    "restore_supported": False, "records": self.records}
        data = json.dumps(manifest, ensure_ascii=True, separators=(",", ":")).encode("ascii")
        if len(data) > MAX_METADATA:
            raise SnapshotRefused("manifest exceeds limit")
        item = tarfile.TarInfo("manifest.json")
        item.mode = 0o600
        item.size = len(data)
        self.archive.addfile(item, io.BytesIO(data))


def capture_offline(root, destination):
    """Call only within the storage authority; no guest path accepted."""
    root, destination = Path(root), Path(destination)
    if root.is_symlink() or destination.name in ("", ".", ".."):
        raise SnapshotRefused("invalid root or destination")
    root = root.resolve(strict=True)
    parent = destination.parent.resolve(strict=True)
    if parent == root or root in parent.parents:
        raise SnapshotRefused("snapshot destination must be outside backing")
    with namespace_lease(root, True) as source:
        parent_fd = os.open(parent, DIR_FLAGS)
        tmp = ".fs4-capture-" + secrets.token_hex(16)
        created = False
        try:
            info = os.fstat(parent_fd)
            if info.st_uid != os.geteuid() or info.st_mode & 0o077:
                raise SnapshotRefused("snapshot directory must be owner-only")
            # Refuse a bind alias of backing or a directory inside it.
            check = os.dup(parent_fd)
            try:
                root_id = os.fstat(source)
                while True:
                    here = os.fstat(check)
                    if (here.st_dev, here.st_ino) == (root_id.st_dev, root_id.st_ino):
                        raise SnapshotRefused("destination aliases backing")
                    up = os.open("..", DIR_FLAGS, dir_fd=check)
                    above = os.fstat(up)
                    os.close(check)
                    check = up
                    if (here.st_dev, here.st_ino) == (above.st_dev, above.st_ino):
                        break
            finally:
                os.close(check)
            fd = os.open(tmp, os.O_CREAT | os.O_EXCL | os.O_WRONLY |
                         os.O_NOFOLLOW | os.O_CLOEXEC, 0o600, dir_fd=parent_fd)
            created = True
            with os.fdopen(fd, "wb") as stream:
                with tarfile.open(fileobj=stream, mode="w") as archive:
                    capture = Capture(archive, source)
                    capture.record(source, "")
                    capture.finish()
                stream.flush()
                os.fsync(stream.fileno())
            # A fully synced regular archive is atomically published without
            # replacing any existing path. No extraction/restore is allowed.
            os.link(tmp, destination.name, src_dir_fd=parent_fd,
                    dst_dir_fd=parent_fd, follow_symlinks=False)
            os.fsync(parent_fd)
        finally:
            if created:
                os.unlink(tmp, dir_fd=parent_fd)
                os.fsync(parent_fd)
            os.close(parent_fd)
    return {"entries": len(capture.records), "bytes": capture.bytes,
            "objects": len(capture.objects), "restore_supported": False}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--backing", type=Path, required=True)
    parser.add_argument("--destination", type=Path, required=True)
    parser.add_argument("--client-uid", type=int, required=True)
    parser.add_argument("--offline-confirm", action="store_true")
    args = parser.parse_args()
    try:
        uid = os.geteuid()
        if not args.offline_confirm or uid == 0 or args.client_uid <= 0 or uid == args.client_uid:
            raise SnapshotRefused("requires dedicated non-root storage UID and explicit offline confirmation")
        print(json.dumps(capture_offline(args.backing, args.destination)))
        return 0
    except (OSError, ValueError, tarfile.TarError) as error:
        print("FS4 CAPTURE REFUSED: " + str(error), file=sys.stderr)
        return 3


if __name__ == "__main__":
    raise SystemExit(main())
