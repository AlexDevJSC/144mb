#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
import errno
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import unittest
from unittest.mock import patch

SCRIPT = Path(__file__).resolve().parents[1] / "scripts/lab-permissions.py"
spec = importlib.util.spec_from_file_location("permissions", SCRIPT)
probe = importlib.util.module_from_spec(spec)
spec.loader.exec_module(probe)


class PermissionsTest(unittest.TestCase):
    def nonroot(self):
        return patch.multiple(probe.os, getuid=lambda: 971, geteuid=lambda: 971)

    def test_root_read_only(self):
        for uid, euid in ((0, 0), (0, 971), (971, 0)):
            with patch.multiple(probe.os, getuid=lambda: uid, geteuid=lambda: euid), \
                 patch.object(probe.os, "setpriority") as change, \
                 patch.object(probe.subprocess, "run") as child:
                self.assertEqual(probe.priority_child()["status"], "ROOT_READ_ONLY")
                self.assertEqual(probe.probe_priority()["status"], "ROOT_READ_ONLY")
                change.assert_not_called()
                child.assert_not_called()

    def test_simulated_reversible(self):
        with self.nonroot(), patch.object(probe.os, "getpriority", side_effect=[0, 1, 0]), \
             patch.object(probe.os, "setpriority") as change:
            self.assertEqual(probe.priority_child()["status"], "REVERSIBLE")
            self.assertEqual([x.args for x in change.call_args_list],
                             [(probe.os.PRIO_PROCESS, 0, 1), (probe.os.PRIO_PROCESS, 0, 0)])

    def test_simulated_denied_restore(self):
        with self.nonroot(), patch.object(probe.os, "getpriority", side_effect=[0, 1]), \
             patch.object(probe.os, "setpriority", side_effect=[None, PermissionError(errno.EACCES, "test")]):
            result = probe.priority_child()
            self.assertEqual(result["status"], "RESTORE_DENIED")
            self.assertEqual(result["errno"], "EACCES")

    def test_simulated_no_range(self):
        with self.nonroot(), patch.object(probe.os, "getpriority", return_value=19), \
             patch.object(probe.os, "setpriority") as change:
            self.assertEqual(probe.priority_child()["status"], "NO_RANGE")
            change.assert_not_called()

    def test_child_failure_is_not_permission_success(self):
        with self.nonroot(), patch.object(probe.subprocess, "run", side_effect=subprocess.TimeoutExpired("probe", 5)):
            self.assertEqual(probe.probe_priority()["status"], "PROBE_UNAVAILABLE")

    def test_gate_unit_suite_has_no_live_markers(self):
        suite = SCRIPT.parent.parent / "tests/test_lab_device_acceptance.py"
        result = subprocess.run([sys.executable, str(suite)], capture_output=True,
                                text=True, timeout=15, check=True)
        self.assertEqual(result.stdout, "")
        for line in result.stderr.splitlines():
            self.assertFalse(line.startswith(("BLOCKED ", "SKIP ", "M7515_DEVICE_ACCEPTANCE ",
                                              "M7516_GATE_IDENTITY ")))

    def test_real_process_reports_actual_identity(self):
        result = subprocess.run([sys.executable, str(SCRIPT), "--scope", "local-test"],
                                capture_output=True, text=True, timeout=10, check=True)
        self.assertTrue(result.stdout.startswith(probe.PREFIX))
        data = json.loads(result.stdout[len(probe.PREFIX):])
        self.assertEqual(data["euid_class"], "ROOT" if probe.os.geteuid() == 0 else "NONROOT")
        self.assertEqual(data["scope"], "local-test")
        self.assertEqual(set(data["devices"]), {"fuse", "ntsync"})
        if probe.os.getuid() == 0 or probe.os.geteuid() == 0:
            self.assertEqual(data["priority_probe"]["status"], "ROOT_READ_ONLY")
        self.assertEqual(len(result.stdout.splitlines()), 1)


if __name__ == "__main__":
    unittest.main()
