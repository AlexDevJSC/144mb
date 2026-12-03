#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""MSI provider admission regression; no arbitrary provider execution."""
import os
from pathlib import Path
import runpy
import stat
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

SOURCE=Path(__file__).resolve().parents[1]/'integration/nt-packages/packages/NT-Application/integration/ntnative-provision'
CODE=runpy.run_path(str(SOURCE))
validate=CODE['validate_msiinfo_stat']
open_provider=CODE['trusted_msiinfo_fd']

class ProviderTrust(unittest.TestCase):
    def test_root_regular_executable(self):
        validate(SimpleNamespace(st_uid=0,st_mode=stat.S_IFREG|0o755))

    def test_unmapped_and_nonroot_are_not_root(self):
        for uid in (65534,1000,1):
            with self.subTest(uid=uid),self.assertRaisesRegex(ValueError,'untrusted system msiinfo'):
                validate(SimpleNamespace(st_uid=uid,st_mode=stat.S_IFREG|0o755))

    def test_unsafe_modes_and_types(self):
        for mode in (stat.S_IFREG|0o775,stat.S_IFREG|0o757,
                     stat.S_IFREG|0o4755,stat.S_IFREG|0o2755,
                     stat.S_IFREG|0o644,stat.S_IFLNK|0o777,
                     stat.S_IFDIR|0o755,stat.S_IFIFO|0o755):
            with self.subTest(mode=oct(mode)),self.assertRaises(ValueError):
                validate(SimpleNamespace(st_uid=0,st_mode=mode))

    def test_rejected_descriptor_is_closed(self):
        with tempfile.TemporaryFile() as temp:
            fd=os.dup(temp.fileno())
            with patch('os.open',return_value=fd):
                with self.assertRaises(ValueError):
                    with open_provider():
                        self.fail('unexpected admission')
            with self.assertRaises(OSError):
                os.fstat(fd)

    def test_admission_pins_descriptor_and_closes(self):
        with tempfile.TemporaryFile() as temp:
            fd=os.dup(temp.fileno())
            with patch('os.open',return_value=fd) as opener,patch('os.fstat',return_value=SimpleNamespace(st_uid=0,st_mode=stat.S_IFREG|0o755)):
                with open_provider() as admitted:
                    self.assertEqual(admitted,fd)
                    self.assertEqual(opener.call_args.args[0],'/usr/bin/msiinfo')
                    self.assertTrue(opener.call_args.args[1]&os.O_NOFOLLOW)
            with self.assertRaises(OSError):
                os.fstat(fd)

if __name__=='__main__': unittest.main()
