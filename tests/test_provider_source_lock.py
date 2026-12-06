#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
import contextlib
import hashlib
import importlib.util
import io
import json
import tempfile
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parents[1] / "scripts/verify-provider-source.py"
spec = importlib.util.spec_from_file_location("verify_provider_source", SCRIPT)
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


class SourceLockTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.source = self.root / "source.c"
        self.source.write_bytes(b"int x;\n")
        self.license = self.root / "LICENSE"
        self.license.write_bytes(b"test license\n")
        self.lock = {
            "schema": 1, "provider": "synthetic",
            "sources": [{"license_path": "LICENSE"}],
            "files": [self.entry(p) for p in (self.source, self.license)]
        }
        self.write_lock()

    @staticmethod
    def entry(p):
        data = p.read_bytes()
        oid = hashlib.sha1(b"blob " + str(len(data)).encode() + b"\0" + data).hexdigest()
        return {"path": p.name, "size": len(data), "git_blob_sha1": oid}

    def write_lock(self):
        (self.root / "source-lock.json").write_text(json.dumps(self.lock))

    def verify(self):
        with contextlib.redirect_stdout(io.StringIO()):
            return module.verify(self.root)

    def test_valid(self):
        self.assertEqual(self.verify()["provider"], "synthetic")

    def test_mutated_same_length(self):
        self.source.write_bytes(b"int y;\n")
        with self.assertRaisesRegex(ValueError, "digest mismatch"):
            self.verify()

    def test_missing(self):
        self.source.unlink()
        with self.assertRaisesRegex(ValueError, "missing source"):
            self.verify()

    def test_symlink(self):
        self.source.unlink()
        self.source.symlink_to(self.license)
        with self.assertRaisesRegex(ValueError, "symlinked source"):
            self.verify()

    def test_extra_file(self):
        (self.root / "extra.c").touch()
        with self.assertRaisesRegex(ValueError, "unlocked source"):
            self.verify()

    def test_duplicate(self):
        self.lock["files"].append(self.lock["files"][0])
        self.write_lock()
        with self.assertRaisesRegex(ValueError, "duplicate"):
            self.verify()

    def test_escape(self):
        self.lock["files"][0]["path"] = "../source.c"
        self.write_lock()
        with self.assertRaisesRegex(ValueError, "invalid bundle path"):
            self.verify()

    def test_missing_license(self):
        self.lock["sources"][0]["license_path"] = "missing"
        self.write_lock()
        with self.assertRaisesRegex(ValueError, "missing locked license"):
            self.verify()


if __name__ == "__main__":
    unittest.main()
