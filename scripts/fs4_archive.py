#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify FS4 capture archives and materialize an explicitly unmanaged tree.

This is not a restore of NT identity-bearing security metadata. No extractall,
no path supplied by a tar member, no overwrite of an existing namespace.
"""
import argparse
import base64
import ctypes
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import stat
import sys
import tarfile
import tempfile
from contextlib import contextmanager
from fs4_snapshot import MAX_BYTES, MAX_ENTRIES, MAX_METADATA, MAX_DEPTH, SnapshotRefused

OBJECT = re.compile(r"objects/[0-9]{8}", re.ASCII)
DIGEST = re.compile(r"[0-9a-f]{64}", re.ASCII)
FIELDS = {"path", "mode", "uid", "gid", "device", "inode", "links", "size",
          "atime_ns", "mtime_ns", "ctime_ns", "xattrs_b64", "kind"}
MAX_ARCHIVE = MAX_BYTES + MAX_METADATA + (MAX_ENTRIES+1)*1024 + 10240


def need(test, message):
    if not test:
        raise SnapshotRefused(message)


def unique_pairs(items):
    result = {}
    for key, value in items:
        need(key not in result, "duplicate JSON member")
        result[key] = value
    return result


@contextmanager
def archive_file(path):
    fd = os.open(path, os.O_RDONLY | os.O_NONBLOCK | os.O_NOFOLLOW | os.O_CLOEXEC)
    with os.fdopen(fd, "rb") as stream:
        info = os.fstat(stream.fileno())
        need(stat.S_ISREG(info.st_mode) and info.st_uid == os.geteuid()
             and not info.st_mode & 0o077 and 1024 <= info.st_size <= MAX_ARCHIVE,
             "expected private, bounded regular archive")
        yield stream
        after = os.fstat(stream.fileno())
        need((info.st_size,info.st_mtime_ns,info.st_ctime_ns) ==
             (after.st_size,after.st_mtime_ns,after.st_ctime_ns),
             "archive changed during operation")


def scan(stream):
    # The writer emits only short ASCII names and ordinary regular members.
    # Parse fixed headers ourselves; do not allow tar PAX/GNU extension
    # records, sparse maps, symlinks, or decompression of attacker data.
    total = os.fstat(stream.fileno()).st_size
    members = {}
    offset = 0
    while offset + 512 <= total:
        stream.seek(offset)
        block = stream.read(512)
        if block == bytes(512):
            need(total-offset >= 1024 and (total-offset)%512 == 0,
                 "missing tar terminator")
            while chunk := stream.read(65536):
                need(not any(chunk), "nonzero trailing tar data")
            return members
        item = tarfile.TarInfo.frombuf(block, "ascii", "strict")
        need(item.type == tarfile.REGTYPE and not item.linkname and
             (item.name == "manifest.json" or OBJECT.fullmatch(item.name)),
             "unexpected archive member")
        need(item.name not in members and len(members) <= MAX_ENTRIES,
             "duplicate or excessive archive members")
        need(0 <= item.size <= (MAX_METADATA if item.name == "manifest.json" else MAX_BYTES),
             "archive member too large")
        start = offset + 512
        offset = start + (item.size+511)//512*512
        need(offset <= total, "truncated archive member")
        members[item.name] = (start, item.size)
    raise SnapshotRefused("missing archive terminator")


def checked_path(value):
    need(type(value) is str and "\0" not in value and len(value)<=8192,
         "invalid manifest path")
    if value:
        parts = value.split("/")
        need(len(parts)<=MAX_DEPTH and all(p not in ("",".","..") and
             len(os.fsencode(p))<=255 for p in parts), "unsafe manifest path")
    return value


def load_manifest(stream, members):
    need("manifest.json" in members, "manifest missing")
    off, size = members["manifest.json"]
    stream.seek(off)
    doc = json.loads(stream.read(size).decode("ascii"), object_pairs_hook=unique_pairs)
    need(type(doc) is dict and set(doc)=={"schema","kind","restore_supported","records"}
         and type(doc["schema"]) is int and doc["schema"]==1
         and doc["kind"]=="fs4-offline-capture" and doc["restore_supported"] is False
         and type(doc["records"]) is list and 1<=len(doc["records"])<=MAX_ENTRIES,
         "unsupported capture manifest")
    paths, objects, inodes = {}, {}, {}
    total = 0
    for rec in doc["records"]:
        need(type(rec) is dict and rec.get("kind") in ("directory","file"),
             "invalid manifest record")
        is_file = rec["kind"]=="file"
        need(set(rec)==FIELDS | ({"object","sha256"} if is_file else set()),
             "invalid manifest fields")
        path = checked_path(rec["path"])
        need(path not in paths, "duplicate namespace path")
        for key in ("mode","uid","gid","device","inode","links","size","atime_ns","mtime_ns","ctime_ns"):
            need(type(rec[key]) is int and -(2**63)<=rec[key]<2**64, "invalid inode metadata")
        need(0<=rec["mode"]<=0o7777 and min(rec[k] for k in
             ("uid","gid","device","inode","size"))>=0 and rec["links"]>0,
             "invalid inode values")
        attrs = rec["xattrs_b64"]
        need(type(attrs) is dict, "invalid extended attributes")
        for name,value in attrs.items():
            need(type(name) is str and 0<len(name)<=255 and "\0" not in name
                 and type(value) is str and len(value)<=MAX_METADATA,
                 "invalid extended attribute")
            try:
                raw=base64.b64decode(value,validate=True)
            except ValueError as exc:
                raise SnapshotRefused("invalid attribute encoding") from exc
            need(base64.b64encode(raw).decode("ascii")==value,"noncanonical attribute encoding")
        paths[path]=rec
        if is_file:
            obj=rec["object"]
            need(type(obj) is str and OBJECT.fullmatch(obj) and obj in members
                 and members[obj][1]==rec["size"] and type(rec["sha256"]) is str
                 and DIGEST.fullmatch(rec["sha256"]), "invalid object reference")
            inode=(rec["device"],rec["inode"])
            need(inodes.setdefault(inode,obj)==obj,"one inode references multiple objects")
            signature=tuple(rec[k] for k in ("device","inode","size","mode","uid","gid","links",
                                             "mtime_ns","ctime_ns","sha256","xattrs_b64"))
            if obj not in objects:
                total+=rec["size"]
                need(total<=MAX_BYTES,"object byte budget exceeded")
                objects[obj]=[signature,0,rec]
            need(objects[obj][0]==signature,"inconsistent hardlink metadata")
            objects[obj][1]+=1
    need("" in paths and paths[""]["kind"]=="directory","root directory missing")
    for path in paths:
        if path:
            parent=path.rpartition("/")[0]
            need(parent in paths and paths[parent]["kind"]=="directory","missing directory parent")
    need(set(members)==set(objects)|{"manifest.json"},"unreferenced archive members")
    for signature,count,rec in objects.values():
        need(count==rec["links"],"incomplete hardlink group")
    return paths,objects,total


def copy_object(stream, member, expected, target=None):
    offset,size=member
    stream.seek(offset)
    h=hashlib.sha256()
    remaining=size
    while remaining:
        chunk=stream.read(min(remaining,1024*1024))
        need(bool(chunk),"truncated object")
        h.update(chunk)
        if target is not None:
            target.write(chunk)
        remaining-=len(chunk)
    need(h.hexdigest()==expected,"object digest mismatch")


def verify_archive(path):
    with archive_file(path) as stream:
        members=scan(stream)
        paths,objects,total=load_manifest(stream,members)
        for obj,(_,_,rec) in objects.items():
            copy_object(stream,members[obj],rec["sha256"])
    return {"entries":len(paths),"objects":len(objects),"bytes":total,"verified":True}


def plain_record(rec, portable_nt_metadata=False):
    # NTFS internal names, DOS8.3, ACLs, ADS, leases, WAL and any
    # identity-bearing metadata need a native remapping protocol.
    # An explicit portable profile may preserve two non-identity-bearing
    # attributes used by guest_files.c (fixed little-endian Windows data).
    need(not any(":" in p or "\\" in p or p.casefold().startswith(("dos83-",".ntdep-",".ntnative","__ntnative",".reg-",".stage-"))
                 for p in rec["path"].split("/") if p),
         "managed NT namespace cannot be restored as plain data")
    need(rec["uid"]==os.geteuid() and rec["gid"]==os.getegid() and
         rec["mode"]&0o7022==0, "identity or special mode requires native restore")
    for name,value in rec["xattrs_b64"].items():
        if portable_nt_metadata and name=="user.ntnative.winattrs":
            raw=base64.b64decode(value,validate=True)
            allowed=0x26 | (1 if rec["kind"]=="directory" else 0)
            need(len(raw)==4 and not int.from_bytes(raw,"little") & ~allowed,
                 "invalid portable Windows attributes")
            continue
        if portable_nt_metadata and name=="user.ntnative.birthtime":
            raw=base64.b64decode(value,validate=True)
            need(len(raw)==8 and int.from_bytes(raw,"little")!=0,
                 "invalid portable Windows creation time")
            continue
        need(name=="security.selinux" or
             (name.startswith("user.") and not name.startswith("user.ntnative")),
             "managed ACL or security metadata requires native restore")


def metadata(path,rec):
    for name,value in rec["xattrs_b64"].items():
        if name!="security.selinux":
            os.setxattr(path,name,base64.b64decode(value,validate=True),follow_symlinks=False)
    os.chmod(path,rec["mode"],follow_symlinks=False)
    os.utime(path,ns=(rec["atime_ns"],rec["mtime_ns"]),follow_symlinks=False)


def sync_dir(path):
    fd=os.open(path,os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW|os.O_CLOEXEC)
    try: os.fsync(fd)
    finally: os.close(fd)


def publish_directory(stage,dest):
    # Linux renameat2 with RENAME_NOREPLACE: never erase even an empty target.
    fn=ctypes.CDLL(None,use_errno=True).renameat2
    fn.argtypes=(ctypes.c_int,ctypes.c_char_p,ctypes.c_int,ctypes.c_char_p,ctypes.c_uint)
    fn.restype=ctypes.c_int
    if fn(-100,os.fsencode(stage),-100,os.fsencode(dest),1):
        err=ctypes.get_errno()
        raise OSError(err,os.strerror(err),str(dest))


def restore_plain(archive,destination,*,portable_nt_metadata=False):
    destination=Path(destination)
    need(destination.name not in ("",".",".."),"invalid destination")
    parent=destination.parent.resolve(strict=True)
    info=parent.stat()
    need(stat.S_ISDIR(info.st_mode) and info.st_uid==os.geteuid() and
         not info.st_mode&0o077,"destination parent must be private")
    dest=parent/destination.name
    need(not os.path.lexists(dest),"destination already exists")
    stage=Path(tempfile.mkdtemp(prefix=".fs4-restore-",dir=parent))
    try:
        with archive_file(archive) as stream:
            members=scan(stream)
            paths,objects,total=load_manifest(stream,members)
            folded=set()
            for path,rec in paths.items():
                plain_record(rec,portable_nt_metadata)
                need(path.casefold() not in folded,"case-fold collision in restored NT namespace")
                folded.add(path.casefold())
            need(paths[""]["mode"]&0o077==0 and paths[""]["mode"]&0o700==0o700,
                 "root must be owner-only")
            dirs=sorted((p for p in paths if paths[p]["kind"]=="directory"),
                        key=lambda p:(p.count("/"),p))
            for path in dirs:
                if path: (stage/path).mkdir(mode=0o700)
            first={}
            for path,rec in paths.items():
                if rec["kind"]!="file": continue
                target=stage/path
                obj=rec["object"]
                if obj in first:
                    os.link(first[obj],target,follow_symlinks=False)
                else:
                    with target.open("xb") as out:
                        copy_object(stream,members[obj],rec["sha256"],out)
                        out.flush()
                        metadata(target,rec)
                        os.fsync(out.fileno())
                    first[obj]=target
            for path in reversed(dirs):
                # Sync using a descriptor opened before applying source mode.
                fd=os.open(stage/path,os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW|os.O_CLOEXEC)
                try:
                    metadata(stage/path,paths[path])
                    os.fsync(fd)
                finally: os.close(fd)
        publish_directory(stage,dest)
        sync_dir(parent)
        return {"entries":len(paths),"objects":len(objects),"bytes":total,
                "restored_plain":not portable_nt_metadata,
                "portable_nt_metadata":portable_nt_metadata,
                "nt_identity_restored":False,"selinux":"destination-policy"}
    finally:
        if stage.exists():
            # Restore staging directory accessibility only; never modify a
            # published destination or follow links.
            for root,dirs,_ in os.walk(stage,topdown=True):
                os.chmod(root,0o700)
                for d in dirs: os.chmod(Path(root)/d,0o700)
            shutil.rmtree(stage)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action",choices=("verify","restore-plain","restore-portable"))
    parser.add_argument("archive",type=Path)
    parser.add_argument("--destination",type=Path)
    parser.add_argument("--offline-confirm",action="store_true")
    args=parser.parse_args()
    try:
        need(os.geteuid()!=0,"run as dedicated non-root storage owner")
        if args.action=="verify":
            need(args.destination is None and not args.offline_confirm,"unexpected restore options")
            result=verify_archive(args.archive)
        else:
            need(args.offline_confirm and args.destination is not None,"explicit offline restore required")
            result=restore_plain(args.archive,args.destination,
                                 portable_nt_metadata=args.action=="restore-portable")
        print(json.dumps(result))
        return 0
    except (OSError,ValueError,TypeError,KeyError,AttributeError,tarfile.TarError) as error:
        print("FS4 ARCHIVE REFUSED: "+str(error),file=sys.stderr)
        return 3


if __name__=="__main__":
    raise SystemExit(main())
