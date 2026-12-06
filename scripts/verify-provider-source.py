#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify a committed provider source bundle without Git, network or root."""
import hashlib
import json
import re
import sys
from pathlib import Path, PurePosixPath


def verify(root):
    root = Path(root)
    manifest_path = root / "source-lock.json"
    if root.is_symlink() or manifest_path.is_symlink():
        raise ValueError("symlinked bundle or manifest")
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    if manifest["schema"] != 1 or not isinstance(manifest["files"], list):
        raise ValueError("unsupported provider lock format")
    names = set()
    for entry in manifest["files"]:
        name = entry["path"]
        rel = PurePosixPath(name)
        if rel.is_absolute() or str(rel) != name or ".." in rel.parts or not rel.parts:
            raise ValueError("invalid bundle path")
        if name in names or name == "source-lock.json":
            raise ValueError("duplicate or reserved bundle path")
        names.add(name)
        path = root
        for part in rel.parts:
            path = path / part
            if path.is_symlink():
                raise ValueError("symlinked source: " + name)
        if not path.is_file():
            raise ValueError("missing source: " + name)
        data = path.read_bytes()
        oid = entry["git_blob_sha1"]
        digest = hashlib.sha1(b"blob " + str(len(data)).encode() + b"\0" + data).hexdigest()
        if (len(data) != entry["size"] or not re.fullmatch(r"[a-f0-9]{40}", oid)
                or digest != oid):
            raise ValueError("source digest mismatch: " + name)
    actual = set()
    for path in root.rglob("*"):
        if path.is_symlink() or not (path.is_dir() or path.is_file()):
            raise ValueError("unexpected source type: " + str(path))
        if path.is_file():
            actual.add(path.relative_to(root).as_posix())
    if actual != names | {"source-lock.json"}:
        raise ValueError("unlocked source files present")
    for source in manifest["sources"]:
        if source["license_path"] not in names:
            raise ValueError("missing locked license")
    print("NT_PROVIDER_SOURCE PASS provider={} files={}".format(manifest["provider"], len(names)))
    return manifest


if __name__ == "__main__":
    try:
        if len(sys.argv) != 2:
            raise ValueError("usage: verify-provider-source.py BUNDLE")
        verify(sys.argv[1])
    except (OSError, ValueError, KeyError, TypeError) as error:
        print("BLOCKED: offline source integrity: " + str(error), file=sys.stderr)
        sys.exit(2)
