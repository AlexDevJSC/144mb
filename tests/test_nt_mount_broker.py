#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
import importlib.util
import os
from pathlib import Path
import stat
from types import SimpleNamespace
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location("broker", Path(__file__).resolve().parents[1] / "scripts/nt-mount-broker.py")
b = importlib.util.module_from_spec(spec)
spec.loader.exec_module(b)

P = Path("/tmp/nt-dos83-fuse.ABC123/view")
S = P.parent
T = "fuse.nt-dos83"


def line(path=P, mount_id=50, kind=T):
    return f"{mount_id} 12 0:80 / {path} rw,nosuid - {kind} nt-dos83 rw\n"


class MountIdentity(unittest.TestCase):
    def test_exact_identity(self):
        self.assertEqual(b.mount_entry(P, line()), (50, T))
        self.assertIsNone(b.mount_entry(P, line(P.with_name("view-other"))))

    def test_stacked_nested_and_malformed_rejected(self):
        for table in (line() + line(mount_id=51), line(P / "nested"), "bad"):
            with self.subTest(table=table), self.assertRaises(ValueError):
                b.mount_entry(P, table)

    def test_cleanup_rejects_replaced_or_unexpected(self):
        for entry in ((51, T), (50, "ext4")):
            with patch.object(b, "current_mount", return_value=entry), \
                 patch.object(b.subprocess, "run") as run:
                with self.assertRaises(ValueError):
                    b.unmount(P, T, (50, T))
                run.assert_not_called()

    def test_cleanup_requires_mount_absent_after_helper(self):
        with patch.object(b, "current_mount", side_effect=[(50, T), None]), \
             patch.object(b.subprocess, "run") as run:
            b.unmount(P, T, (50, T))
            run.assert_called_once_with([b.HELPER, "-u", str(P)], check=True, timeout=10)
        with patch.object(b, "current_mount", return_value=(50, T)), \
             patch.object(b.subprocess, "run"):
            with self.assertRaises(ValueError):
                b.unmount(P, T, (50, T))

    def test_no_mount_no_helper(self):
        with patch.object(b, "current_mount", return_value=None), \
             patch.object(b.subprocess, "run") as run:
            b.unmount(P, T, None)
            run.assert_not_called()


class Admission(unittest.TestCase):
    def test_reject_arbitrary_and_existing_mount(self):
        with self.assertRaises(ValueError):
            b.session_paths(Path("/home/user"), "provider")
        with patch.object(b, "private_directory", return_value=SimpleNamespace(st_mode=0o700)), \
             patch.object(b, "current_mount", return_value=(50, T)):
            with self.assertRaises(ValueError):
                b.session_paths(S, "provider")

    def test_reject_public_session(self):
        with patch.object(b, "private_directory", return_value=SimpleNamespace(st_mode=0o755)):
            with self.assertRaises(ValueError):
                b.session_paths(S, "provider")

    def test_fixed_commands(self):
        daemon = Path("/work/build/nt-dos83-fuse")
        info = SimpleNamespace(st_mode=stat.S_IFREG | 0o755)
        with patch.object(Path, "lstat", return_value=info):
            self.assertEqual(b.command_for(daemon, S, "provider", P),
                             [str(daemon), str(S / "lower"), str(P), "-f"])
            self.assertEqual(b.command_for(daemon, S, "control", S / "control"),
                             ["/work/build/fuse-mount-control", str(S / "control")])
        with self.assertRaises(ValueError):
            b.command_for(Path("/bin/sh"), S, "provider", P)

    def test_reject_symlink_directory(self):
        with patch.object(Path, "lstat", return_value=SimpleNamespace(st_mode=stat.S_IFLNK, st_uid=os.geteuid())):
            with self.assertRaises(ValueError):
                b.private_directory(S)

    def test_child_failure_preserved_and_no_fake_pass(self):
        child = SimpleNamespace(poll=lambda: 3)
        with patch.object(b.signal, "signal"), \
             patch.object(b.subprocess, "Popen", return_value=child), \
             patch.object(b, "current_mount", return_value=None), \
             patch.object(b, "unmount") as unmount, patch.object(b, "stop_child") as stop:
            self.assertEqual(b.supervise(["test"], P, T), 3)
            unmount.assert_called_once_with(P, T, None)
            stop.assert_called_once_with(child)


if __name__ == "__main__":
    unittest.main()
