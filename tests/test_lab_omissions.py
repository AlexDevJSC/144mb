#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
import contextlib
import importlib.util
import io
import json
from pathlib import Path
import unittest

spec = importlib.util.spec_from_file_location("omissions", Path(__file__).resolve().parents[1] / "scripts/report-lab-omissions.py")
report = importlib.util.module_from_spec(spec)
spec.loader.exec_module(report)


class Report(unittest.TestCase):
    def output(self, lines, command=0, capture=0):
        stream = io.StringIO()
        with contextlib.redirect_stdout(stream):
            report.emit(lines, command, capture)
        return [json.loads(line.split(" ", 1)[1]) for line in stream.getvalue().splitlines()]

    def test_exact_omissions(self):
        rows = self.output(["SKIP mounted FUSE\n", " SKIPPED: mounted FUSE\n",
                            "BLOCKED NTSYNC\n", "PASS no skips\n",
                            "compiler text contains SKIP\n"])
        self.assertEqual(rows[-1]["omission_lines"], 3)
        self.assertEqual(rows[-1]["distinct_omissions"], 2)
        self.assertEqual(rows[-1]["status"], "INCOMPLETE")

    def test_failures_preserved(self):
        for command, capture in ((2, 0), (0, 1), (2, 1)):
            self.assertEqual(self.output([], command, capture)[-1]["status"], "FAIL")

    def test_no_omissions_not_certification(self):
        self.assertEqual(self.output(["PASS fixture"])[-1]["status"], "NO_EXPLICIT_OMISSIONS")

    def test_security_distinct_from_parity(self):
        rows = self.output(["M7510_SECURITY standalone=PASS strict=19/20 topology=DEFAULT_vs_LIMITED linked=UNSUPPORTED"])
        self.assertEqual(rows[-1]["strict_windows_security"], "19/20")
        self.assertEqual(rows[-1]["standalone_security_policy_reports"], 1)

    def test_bounded_output(self):
        rows = self.output([f"SKIP {i:02} " + "x"*300 for i in range(30)])
        self.assertEqual(len(rows), 26)
        self.assertEqual(rows[-1]["unlisted_distinct"], 6)
        self.assertTrue(rows[1]["detail_truncated"])


if __name__ == "__main__":
    unittest.main()
