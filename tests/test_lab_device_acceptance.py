#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
import contextlib
import importlib.util
import io
from pathlib import Path
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location(
    "gate", Path(__file__).resolve().parents[1] / "scripts/run-lab-device-acceptance.py")
gate = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gate)


class EvidenceTest(unittest.TestCase):
    def evidence(self, name, markers, exit_code=0):
        evidence = gate.Evidence(name)
        for marker in markers:
            evidence.observe(marker)
        return evidence.result(exit_code)

    def test_complete_real_markers(self):
        for name in gate.TARGETS:
            markers = gate.report.EVIDENCE[name]
            self.assertEqual(self.evidence(name, markers)["status"], "OBSERVED")
            self.assertEqual(self.evidence(name, markers[:-1])["status"], "INCOMPLETE")

    def test_zero_and_duplicates_not_enough(self):
        for name in gate.TARGETS:
            marker = gate.report.EVIDENCE[name][0]
            self.assertEqual(self.evidence(name, [])["status"], "INCOMPLETE")
            self.assertEqual(self.evidence(name, [marker]*10)["markers"], 1)

    def test_omissions_and_failures(self):
        for name in gate.TARGETS:
            markers = list(gate.report.EVIDENCE[name])
            self.assertEqual(self.evidence(name, markers+["SKIP test"])["status"], "INCOMPLETE")
            self.assertEqual(self.evidence(name, markers, 2)["status"], "FAIL")
            self.assertEqual(self.evidence(name, ["BLOCKED admission"], 2)["status"], "BLOCKED_OR_FAILED")

    def test_wrong_device_not_evidence(self):
        self.assertEqual(self.evidence("fuse", gate.report.EVIDENCE["ntsync"])["markers"], 0)

    def test_both_gates_run_even_after_failure(self):
        with patch.object(gate.os, "geteuid", return_value=1000), \
             patch.object(gate.sys, "argv", ["gate", "make"]), \
             patch.object(gate, "run_device", side_effect=[{"status": "FAIL"}, {"status": "OBSERVED"}]) as run:
            stream = io.StringIO()
            with contextlib.redirect_stdout(stream):
                self.assertEqual(gate.main(), 1)
            self.assertEqual(len(stream.getvalue().splitlines()), 2)
            self.assertTrue(all(line.startswith("M7515_DEVICE_ACCEPTANCE ") for line in stream.getvalue().splitlines()))
            self.assertEqual([call.args for call in run.call_args_list], [("fuse", "make"), ("ntsync", "make")])

    def test_root_refused(self):
        with patch.object(gate.os, "geteuid", return_value=0), \
             patch.object(gate.sys, "argv", ["gate", "make"]), \
             patch.object(gate, "run_device") as run:
            stream = io.StringIO()
            with contextlib.redirect_stdout(stream):
                self.assertEqual(gate.main(), 2)
            self.assertEqual(stream.getvalue().strip(), "BLOCKED M7515 device acceptance requires a nonroot identity")
            omissions, _ = gate.report.collect(stream.getvalue().splitlines())
            self.assertEqual(sum(omissions.values()), 1)
            run.assert_not_called()


if __name__ == "__main__":
    unittest.main()
