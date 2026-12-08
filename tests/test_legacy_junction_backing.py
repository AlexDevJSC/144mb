#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
import errno
import importlib.util
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location("backing", Path(__file__).resolve().parents[1] / "scripts/select-legacy-junction-backing.py")
backing = importlib.util.module_from_spec(spec)
spec.loader.exec_module(backing)


class Select(unittest.TestCase):
    def test_capacity_fallback(self):
        with tempfile.TemporaryDirectory() as first, tempfile.TemporaryDirectory() as second:
            with patch.object(os, "setxattr", side_effect=[OSError(errno.ENOSPC, "limit"), None]) as put, \
                 patch.object(os, "getxattr", return_value=backing.VALUE), patch.object(os, "removexattr"):
                self.assertEqual(backing.select((first, second)), second)
                self.assertEqual(put.call_count, 2)
                self.assertEqual(len(put.call_args.args[2]), 4136)
            self.assertEqual(list(Path(first).iterdir()), [])
            self.assertEqual(list(Path(second).iterdir()), [])

    def test_unexpected_error_is_failure(self):
        with tempfile.TemporaryDirectory() as base, patch.object(os, "setxattr", side_effect=OSError(errno.EACCES, "denied")):
            with self.assertRaises(PermissionError):
                backing.select((base,))

    def test_mismatch_is_failure(self):
        with tempfile.TemporaryDirectory() as base, patch.object(os, "setxattr"), patch.object(os, "getxattr", return_value=b"wrong"):
            with self.assertRaisesRegex(RuntimeError, "mismatch"):
                backing.select((base,))

    def test_no_candidate_is_failure(self):
        with tempfile.TemporaryDirectory() as base, patch.object(os, "setxattr", side_effect=OSError(errno.E2BIG, "limit")):
            with self.assertRaisesRegex(RuntimeError, "no disposable backing"):
                backing.select((base,))


if __name__ == "__main__":
    unittest.main()
