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

    def test_physical_evidence_never_inferred_from_exit(self):
        evidence = self.output([])[-1]["physical_evidence"]
        self.assertTrue(all(x["status"] == "NOT_OBSERVED" for x in evidence.values()))
        evidence = self.output(["PASS M7514 synthetic multigroup inheritance, denial and commit (NOT physical)"])[-1]["physical_evidence"]
        self.assertEqual(evidence["multigroup_synthetic"]["status"], "OBSERVED")
        self.assertEqual(evidence["multigroup_physical_contract"]["status"], "NOT_OBSERVED")

    def test_device_contract_requires_all_markers(self):
        markers = list(report.EVIDENCE["fuse"])
        self.assertEqual(self.output(markers[:-1])[-1]["physical_evidence"]["fuse"]["status"], "PARTIAL_EVIDENCE")
        self.assertEqual(self.output(markers)[-1]["physical_evidence"]["fuse"]["status"], "OBSERVED")
        self.assertEqual(self.output(markers + ["SKIP P2.3 mounted-FUSE integration (independent control mount permission denied)"])[-1]["physical_evidence"]["fuse"]["status"], "INCOMPLETE")
        self.assertEqual(self.output(markers, capture=1)[-1]["physical_evidence"]["fuse"]["status"], "UNVERIFIED_COMMAND_FAILURE")
        markers = list(report.EVIDENCE["ntsync"])
        self.assertEqual(self.output(markers)[-1]["physical_evidence"]["ntsync"]["status"], "OBSERVED")
        self.assertEqual(self.output(markers[1:])[-1]["physical_evidence"]["ntsync"]["status"], "PARTIAL_EVIDENCE")

    def test_multithread_requires_positive_transition(self):
        markers = list(report.EVIDENCE["scheduler_multithread"])
        self.assertEqual(self.output(markers)[-1]["physical_evidence"]["scheduler_multithread"]["status"], "PARTIAL_EVIDENCE")
        self.assertEqual(self.output(markers + ["PASS privileged multithread priority transition 0->4"])[-1]["physical_evidence"]["scheduler_multithread"]["status"], "OBSERVED")
        self.assertEqual(self.output(markers + ["PASS privileged multithread priority transition 0->3"])[-1]["physical_evidence"]["scheduler_multithread"]["status"], "PARTIAL_EVIDENCE")

    def test_real_root_blocker_remains_mandatory(self):
        rows = self.output(["BLOCKED M7515 device acceptance requires a nonroot identity"])
        self.assertEqual(rows[0]["core"], "INCOMPLETE")
        self.assertEqual(rows[0]["required_omissions"], 1)

    def test_permission_snapshot_is_diagnostic_not_acceptance(self):
        snapshot = {"scope": "regression", "uid_class": "NONROOT",
                    "euid_class": "NONROOT", "cap_sys_nice": False,
                    "priority_probe": {"status": "RESTORE_DENIED", "errno": "EACCES"}}
        lines = ["M7516_PERMISSIONS " + json.dumps(snapshot)]
        rows = self.output(lines)
        self.assertEqual(rows[-1]["permission_diagnostics"]["priority_probe"]["status"], "RESTORE_DENIED")
        self.assertEqual(rows[-1]["omission_lines"], 0)
        self.assertEqual(rows[-1]["physical_evidence"]["scheduler_multithread"]["status"], "NOT_OBSERVED")
        snapshot["scope"] = "local-test"
        self.assertEqual(self.output(["M7516_PERMISSIONS " + json.dumps(snapshot)])[-1]["permission_diagnostics"], "NOT_OBSERVED")
        self.assertEqual(self.output(["M7516_PERMISSIONS invalid"])[-1]["permission_diagnostics"], "NOT_OBSERVED")

    def test_device_visibility_diagnostic_is_not_acceptance(self):
        sample = {"name": "fuse", "node": "ENOENT", "sysfs": "NOT_VISIBLE",
                  "open": "BLOCKED_ENOENT", "service": "NOT_OBSERVED",
                  "proc_misc": "LISTED", "proc_modules": "NOT_LISTED",
                  "visibility": "REGISTERED_NODE_MISSING"}
        rows = self.output(["M7513_DEVICE " + json.dumps(sample),
                            "SKIP P2.3 mounted-FUSE integration"])
        self.assertEqual(rows[1]["visibility"], "REGISTERED_NODE_MISSING")
        self.assertEqual(rows[-1]["physical_evidence"]["fuse"]["status"], "INCOMPLETE")
        sample["visibility"] = "PASS"
        sample["proc_misc"] = "arbitrary"
        rows = self.output(["M7513_DEVICE " + json.dumps(sample)])
        self.assertEqual(rows[1]["visibility"], "NOT_OBSERVED")
        self.assertEqual(rows[1]["proc_misc"], "NOT_OBSERVED")
        self.assertEqual(rows[-1]["physical_evidence"]["fuse"]["status"], "NOT_OBSERVED")

    def test_bounded_output(self):
        rows = self.output([f"SKIP {i:02} " + "x"*300 for i in range(30)])
        self.assertEqual(len(rows), 26)
        self.assertEqual(rows[-1]["unlisted_distinct"], 6)
        self.assertTrue(rows[1]["detail_truncated"])


if __name__ == "__main__":
    unittest.main()
