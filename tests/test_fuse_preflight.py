#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
import errno
import importlib.util
import os
from pathlib import Path
import stat
from types import SimpleNamespace
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location("preflight", Path(__file__).resolve().parents[1] / "scripts/fuse-preflight.py")
probe = importlib.util.module_from_spec(spec)
spec.loader.exec_module(probe)
CHAR = SimpleNamespace(st_mode=stat.S_IFCHR | 0o660, st_rdev=123)
REG = SimpleNamespace(st_mode=stat.S_IFREG | 0o755, st_uid=0)


class Device(unittest.TestCase):
    def test_missing_and_denied(self):
        for error in (errno.ENOENT, errno.EACCES, errno.EPERM, errno.ENODEV):
            with self.subTest(error=error), patch.object(os, "stat", side_effect=OSError(error, "synthetic")):
                self.assertEqual(probe.device_status(), (77, "DEVICE_" + errno.errorcode[error]))

    def test_non_character_and_unknown(self):
        with patch.object(os, "stat", return_value=REG):
            self.assertEqual(probe.device_status(), (1, "DEVICE_NOT_CHARACTER"))
        with patch.object(os, "stat", side_effect=OSError(errno.EIO, "synthetic")):
            self.assertEqual(probe.device_status(), (1, "DEVICE_EIO"))

    def test_real_open_contract(self):
        with patch.object(os, "stat", return_value=CHAR), patch.object(os, "open", return_value=9) as op, \
             patch.object(os, "fstat", return_value=CHAR), patch.object(os, "close") as close:
            self.assertEqual(probe.device_status(), (0, "DEVICE_OPEN_OK"))
            op.assert_called_once_with("/dev/fuse", os.O_RDWR | os.O_CLOEXEC)
            close.assert_called_once_with(9)

    def test_identity_change(self):
        with patch.object(os, "stat", return_value=CHAR), patch.object(os, "open", return_value=9), \
             patch.object(os, "fstat", return_value=SimpleNamespace(st_mode=CHAR.st_mode, st_rdev=124)), \
             patch.object(os, "close") as close:
            self.assertEqual(probe.device_status(), (1, "DEVICE_IDENTITY_CHANGED"))
            close.assert_called_once_with(9)

    def test_open_denied(self):
        with patch.object(os, "stat", return_value=CHAR), patch.object(os, "open", side_effect=OSError(errno.EPERM, "synthetic")):
            self.assertEqual(probe.device_status(), (77, "DEVICE_EPERM"))


class MountPolicy(unittest.TestCase):
    def test_no_new_privileges_and_helper(self):
        helper = SimpleNamespace(st_mode=stat.S_IFREG | stat.S_ISUID | 0o755, st_uid=0)
        with patch.object(Path, "read_text", return_value="NoNewPrivs: 1\nSeccomp: 2\nCapEff: 0000000000000000\n"), \
             patch.object(probe.shutil, "which", return_value="/usr/bin/fusermount3"), \
             patch.object(os, "stat", return_value=helper), \
             patch.object(os, "statvfs", return_value=SimpleNamespace(f_flag=os.ST_NOSUID)):
            result = probe.mount_policy()
            self.assertEqual(result["no_new_privs"], 1)
            self.assertEqual(result["seccomp"], 2)
            self.assertFalse(result["cap_sys_admin"])
            self.assertTrue(result["helper_setuid"])
            self.assertTrue(result["helper_nosuid"])
            self.assertTrue(result["helper_trusted"])

    def test_missing_policy_is_unknown(self):
        with patch.object(Path, "read_text", side_effect=OSError), \
             patch.object(probe.shutil, "which", return_value=None), \
             patch.object(os, "stat", side_effect=OSError):
            self.assertTrue(all(v is None for v in probe.mount_policy().values()))


class Helper(unittest.TestCase):
    def test_path(self):
        with patch.object(probe.shutil, "which", return_value="/usr/bin/fusermount3"):
            self.assertEqual(probe.helper_status(), (0, "HELPER_PATH_OK"))

    def test_system_path(self):
        with patch.object(probe.shutil, "which", return_value=None), patch.object(os, "stat", return_value=REG), \
             patch.object(os, "access", return_value=True):
            self.assertEqual(probe.helper_status(), (0, "HELPER_SYSTEM_PATH"))

    def test_missing(self):
        with patch.object(probe.shutil, "which", return_value=None), patch.object(os, "stat", side_effect=FileNotFoundError):
            self.assertEqual(probe.helper_status(), (77, "HELPER_MISSING_OR_NOT_EXECUTABLE"))

    def test_untrusted_fallback(self):
        with patch.object(probe.shutil, "which", return_value=None), \
             patch.object(os, "stat", return_value=SimpleNamespace(st_mode=stat.S_IFREG | 0o777, st_uid=0)), \
             patch.object(os, "access", return_value=True):
            self.assertEqual(probe.helper_status(), (77, "HELPER_MISSING_OR_NOT_EXECUTABLE"))


if __name__ == "__main__":
    unittest.main()
