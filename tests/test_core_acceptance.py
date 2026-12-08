#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
import importlib.util
from pathlib import Path
import unittest

spec = importlib.util.spec_from_file_location("policy", Path(__file__).resolve().parents[1] / "scripts/core-acceptance.py")
policy = importlib.util.module_from_spec(spec)
spec.loader.exec_module(policy)


class CorePolicy(unittest.TestCase):
    def test_exact_environment_reasons(self):
        logs = [
            "SKIP P2.3 mounted-FUSE integration (M7512_FUSE_PREFLIGHT device=DEVICE_ENOENT helper=HELPER_PATH_OK euid=971)",
            "SKIP NTSYNC admission blocked: No such file or directory",
            "SKIP positive boost: unprivileged or not opted in",
            "SKIP positive multithread priority transition: host cannot safely restore nice",
            "SKIP positive multithread priority transition: inherited nice leaves no representable +4 target",
            "SKIP process group inheritance: host has one allowed Linux CPU group",
        ]
        result = policy.classify(logs)
        self.assertEqual(result["core"], "PASS")
        self.assertEqual(result["extensions"], "NOT_FULLY_TESTED")
        self.assertEqual(sum(result["optional_omissions"].values()), 6)

    def test_real_failure_never_optional(self):
        self.assertEqual(policy.classify(["SKIP NTSYNC unavailable: No such file or directory"], 2)["core"], "FAIL")

    def test_unknown_omission_blocks(self):
        for line in ("SKIP external-PE sandbox test: Bubblewrap could not prepare isolation",
                     "SKIP P2.3 mounted-FUSE integration (unexpected daemon failure)",
                     "SKIP P2.3 mounted-FUSE integration (M7512_FUSE_PREFLIGHT device=DEVICE_OPEN_OK helper=HELPER_PATH_OK euid=971)",
                     "BLOCKED NTSYNC unavailable: No such file or directory",
                     "SKIP host lease lifecycle: run as unprivileged user (root intentionally rejected)",
                     "SKIP legacy large junction xattr (filesystem limit)",
                     "SKIP process group inheritance: host has one allowed Linux CPU group but other error"):
            with self.subTest(line=line):
                self.assertEqual(policy.classify([line])["core"], "INCOMPLETE")

    def test_no_claim_of_extension_pass(self):
        result = policy.classify(["PASS actual fixture"])
        self.assertEqual(result["core"], "PASS")
        self.assertEqual(result["extensions"], "NO_EXPLICIT_OMISSIONS")


if __name__ == "__main__":
    unittest.main()
