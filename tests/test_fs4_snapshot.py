#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
import base64
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"scripts"))
from fs4_snapshot import capture_offline, namespace_lease, SnapshotRefused
from fs4_archive import verify_archive, restore_plain


class OfflineCapture(unittest.TestCase):
    def setUp(self):
        tmp=tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root=Path(tmp.name)/"backing"
        self.root.mkdir(mode=0o700)
        self.dest=Path(tmp.name)/"capture.tar"

    def test_bytes_xattrs_and_hardlinks(self):
        data=b"FS4 content\x00\xff"
        (self.root/"data").write_bytes(data)
        os.link(self.root/"data",self.root/"alias")
        os.setxattr(self.root/"data","user.ntnative.test",b"descriptor\x00")
        stats=capture_offline(self.root,self.dest)
        self.assertEqual(stats["objects"],1)
        self.assertEqual(stats["entries"],3)
        self.assertEqual(self.dest.stat().st_mode&0o777,0o600)
        with tarfile.open(self.dest) as archive:
            with archive.extractfile("manifest.json") as stream:
                manifest=json.load(stream)
            rec={r["path"]:r for r in manifest["records"]}
            self.assertFalse(manifest["restore_supported"])
            self.assertEqual(rec["data"]["object"],rec["alias"]["object"])
            self.assertEqual(rec["data"]["inode"],rec["alias"]["inode"])
            self.assertEqual(rec["data"]["sha256"],hashlib.sha256(data).hexdigest())
            self.assertEqual(base64.b64decode(rec["data"]["xattrs_b64"]["user.ntnative.test"]),b"descriptor\x00")
            with archive.extractfile(rec["data"]["object"]) as stream:
                self.assertEqual(stream.read(),data)
        old=self.dest.read_bytes()
        with self.assertRaises(FileExistsError):
            capture_offline(self.root,self.dest)
        self.assertEqual(self.dest.read_bytes(),old)

    def test_verify_and_restore_plain(self):
        (self.root/"sub").mkdir(mode=0o700)
        data=b"persistent\x00bytes"
        source=self.root/"sub"/"file"
        source.write_bytes(data)
        source.chmod(0o640)
        os.setxattr(source,"user.example",b"data")
        os.link(source,self.root/"alias")
        capture_offline(self.root,self.dest)
        self.assertEqual(verify_archive(self.dest)["objects"],1)
        target=self.root.parent/"restored"
        self.assertTrue(restore_plain(self.dest,target)["restored_plain"])
        copy=target/"sub"/"file"
        self.assertEqual(copy.read_bytes(),data)
        self.assertEqual(copy.stat().st_ino,(target/"alias").stat().st_ino)
        self.assertNotEqual(copy.stat().st_ino,source.stat().st_ino)
        self.assertEqual(copy.stat().st_mode&0o777,0o640)
        self.assertEqual(os.getxattr(copy,"user.example"),b"data")
        with self.assertRaises(SnapshotRefused):
            restore_plain(self.dest,target)
        self.assertEqual(copy.read_bytes(),data)
        with tarfile.open(self.dest) as a:
            offset=a.getmember("objects/00000000").offset_data
        with self.dest.open("r+b") as f:
            f.seek(offset);f.write(b"X")
        with self.assertRaises(SnapshotRefused):
            verify_archive(self.dest)
        with self.assertRaises(SnapshotRefused):
            restore_plain(self.dest,self.root.parent/"bad")
        self.assertFalse((self.root.parent/"bad").exists())
        self.assertFalse(list(self.root.parent.glob(".fs4-restore-*")))

    def test_managed_snapshot_verifiable_but_restore_refused(self):
        f=self.root/"managed"
        f.write_bytes(b"data")
        os.setxattr(f,"user.ntnative.security.sd",b"identity-bearing")
        capture_offline(self.root,self.dest)
        self.assertTrue(verify_archive(self.dest)["verified"])
        with self.assertRaises(SnapshotRefused):
            restore_plain(self.dest,self.root.parent/"managed")
        self.assertFalse((self.root.parent/"managed").exists())

    def test_portable_windows_attributes(self):
        f=self.root/"data"
        f.write_bytes(b"portable")
        os.link(f,self.root/"alias")
        attrs=(0x26).to_bytes(4,"little")
        birth=(133000000000000000).to_bytes(8,"little")
        os.setxattr(f,"user.ntnative.winattrs",attrs)
        os.setxattr(f,"user.ntnative.birthtime",birth)
        capture_offline(self.root,self.dest)
        target=self.root.parent/"portable"
        with self.assertRaises(SnapshotRefused):
            restore_plain(self.dest,target)
        result=restore_plain(self.dest,target,portable_nt_metadata=True)
        self.assertTrue(result["portable_nt_metadata"])
        self.assertFalse(result["nt_identity_restored"])
        self.assertEqual(os.getxattr(target/"data","user.ntnative.winattrs"),attrs)
        self.assertEqual(os.getxattr(target/"alias","user.ntnative.birthtime"),birth)
        self.assertEqual((target/"data").stat().st_ino,(target/"alias").stat().st_ino)
        self.assertEqual((target/"data").read_bytes(),b"portable")
        # Even the explicit portable path cannot restore security/identity
        # attributes or unrecognized bits.
        self.dest.unlink()
        os.setxattr(f,"user.ntnative.winattrs",(0x400).to_bytes(4,"little"))
        capture_offline(self.root,self.dest)
        with self.assertRaises(SnapshotRefused):
            restore_plain(self.dest,self.root.parent/"invalid",portable_nt_metadata=True)
        self.dest.unlink()
        os.setxattr(f,"user.ntnative.winattrs",attrs)
        os.setxattr(f,"user.ntnative.security.sd",b"identity-bearing")
        capture_offline(self.root,self.dest)
        with self.assertRaises(SnapshotRefused):
            restore_plain(self.dest,self.root.parent/"managed-portable",portable_nt_metadata=True)
        self.assertFalse((self.root.parent/"managed-portable").exists())

    def test_quiesce_conflict_and_recovery(self):
        with namespace_lease(self.root,False):
            with self.assertRaises(SnapshotRefused):
                capture_offline(self.root,self.dest)
            self.assertFalse(self.dest.exists())
        with namespace_lease(self.root,True):
            with self.assertRaises(SnapshotRefused):
                with namespace_lease(self.root,False):
                    pass
        self.assertEqual(capture_offline(self.root,self.dest)["entries"],1)

    def test_reject_aliases_and_cleanup(self):
        (self.root/"link").symlink_to("/etc/passwd")
        with self.assertRaises(SnapshotRefused):
            capture_offline(self.root,self.dest)
        (self.root/"link").unlink()
        (self.root/"data").write_bytes(b"outside hardlink")
        os.link(self.root/"data",self.root.parent/"external")
        with self.assertRaises(SnapshotRefused):
            capture_offline(self.root,self.dest)
        with self.assertRaises(SnapshotRefused):
            capture_offline(self.root,self.root/"inside.tar")
        self.assertFalse(self.dest.exists())
        self.assertFalse(list(self.dest.parent.glob(".fs4-capture-*")))

    def test_cli_refuses_unconfirmed_and_same_identity(self):
        cmd=[sys.executable,str(Path(__file__).resolve().parents[1]/"scripts/fs4_snapshot.py"),
             "--backing",str(self.root),"--destination",str(self.dest),"--client-uid",str(os.geteuid())]
        for extra in ([],["--offline-confirm"]):
            self.assertEqual(subprocess.run(cmd+extra,capture_output=True,timeout=10).returncode,3)


if __name__=="__main__":
    unittest.main()
