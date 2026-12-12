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

ROOT = Path(__file__).resolve().parents[1]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


d = load("device_diag", "scripts/lab-kernel-devices.py")
u = load("device_upgrade", "scripts/prepare-lab-device-upgrade.py")
NODE = SimpleNamespace(st_mode=stat.S_IFCHR | 0o666, st_uid=0, st_rdev=os.makedev(10, 229))
AGENT = """import pathlib
import re
PROFILES = {'full': []}
SKIP = re.compile('SKIP')
def sandbox(work):
    a = ['bwrap', '--cap-drop', 'ALL', '--dev', '/dev']
    for path in ['/etc/ld.so.cache','/etc/nsswitch.conf','/etc/fonts','/etc/localtime','/etc/alternatives']:
        pass
    return a
def execute(work,args,logpath,seconds):
    command=sandbox(work)+args
    return command
def test(work,cfg,run,results,steps):
    for outer in [1]:
        for inner in [1]:
            for name,targets in steps:
                results[name]=execute(work,['make','-j'+str(cfg['jobs']),*targets],run/(name+'.log'),cfg['step_timeout'])
"""


class Diagnostics(unittest.TestCase):
    def test_missing(self):
        with patch.object(Path, "read_text", side_effect=FileNotFoundError), \
             patch.object(os, "lstat", side_effect=FileNotFoundError(errno.ENOENT, "test")):
            result = d.inspect("fuse")
            self.assertEqual(result["open"], "BLOCKED_ENOENT")
            self.assertEqual(result["sysfs"], "NOT_VISIBLE")

    def test_real_open_contract(self):
        for name, flags in d.DEVICES.items():
            with patch.object(Path, "read_text", return_value="10:229"), \
                 patch.object(os, "lstat", return_value=NODE), \
                 patch.object(os, "open", return_value=9) as op, \
                 patch.object(os, "fstat", return_value=NODE), patch.object(os, "close") as close:
                self.assertEqual(d.inspect(name)["open"], "OK")
                op.assert_called_once_with("/dev/"+name, flags | os.O_CLOEXEC | os.O_NOFOLLOW)
                close.assert_called_once_with(9)

    def test_mismatch_and_symlink(self):
        with patch.object(Path, "read_text", return_value="10:1"), \
             patch.object(os, "lstat", return_value=NODE), patch.object(os, "open") as op:
            self.assertEqual(d.inspect("fuse")["node"], "REJECTED_SYSFS_MISMATCH")
            op.assert_not_called()
        with patch.object(Path, "read_text", return_value="10:229"), \
             patch.object(os, "lstat", return_value=SimpleNamespace(st_mode=stat.S_IFLNK, st_uid=0)):
            self.assertEqual(d.inspect("fuse")["node"], "REJECTED_TYPE_OR_OWNER")

    def test_mapped_owner_and_exact_registration(self):
        mapped = SimpleNamespace(st_mode=stat.S_IFCHR | 0o660,
                                 st_uid=65534, st_gid=65534,
                                 st_rdev=os.makedev(10, 229))
        for registration, expected in (((10, 229), "OK"),
                                       ((10, 228), "NOT_TESTED"),
                                       (None, "NOT_TESTED")):
            with self.subTest(registration=registration), \
                 patch.object(Path, "read_text", side_effect=FileNotFoundError), \
                 patch.object(d, "registered_misc", return_value=registration), \
                 patch.object(os, "lstat", return_value=mapped), \
                 patch.object(os, "open", return_value=9) as op, \
                 patch.object(os, "fstat", return_value=mapped), patch.object(os, "close"):
                result = d.inspect("fuse")
                self.assertEqual(result["open"], expected)
                self.assertEqual(result["uid"], 65534)
                self.assertEqual(op.call_count, int(expected == "OK"))

    def test_exact_misc_minor(self):
        for listing, expected in (("42 ntsync\n43 ntsync_extra\n", (10, 42)),
                                  ("42 ntsync\n43 ntsync\n", None),
                                  ("-1 ntsync\n", None),
                                  ("42 ntsync_extra\n", None)):
            with patch.object(Path, "read_text", return_value=listing):
                self.assertEqual(d.registered_misc("ntsync"), expected)

    def test_kernel_listing_exact_names_and_unavailable(self):
        with patch.object(Path, "read_text", return_value="229 fuse_extra\n228 fuse\n"):
            self.assertEqual(d.kernel_listing("/proc/misc", "fuse", 1), "LISTED")
            self.assertEqual(d.kernel_listing("/proc/misc", "ntsync", 1), "NOT_LISTED")
        with patch.object(Path, "read_text", side_effect=PermissionError):
            self.assertEqual(d.kernel_listing("/proc/misc", "fuse", 1), "UNAVAILABLE")

    def test_missing_node_classification(self):
        for name in d.DEVICES:
            base = {"name": name, "node": "ENOENT", "sysfs": "NOT_VISIBLE",
                    "open": "BLOCKED_ENOENT", "service": "NOT_OBSERVED"}
            for misc, module, changes, expected in (
                ("LISTED", "NOT_LISTED", {}, "REGISTERED_NODE_MISSING"),
                ("UNAVAILABLE", "NOT_LISTED", {"sysfs": "10:229"}, "REGISTERED_NODE_MISSING"),
                ("NOT_LISTED", "LISTED", {}, "MODULE_LISTED_REGISTRATION_UNCONFIRMED"),
                ("UNAVAILABLE", "UNAVAILABLE", {}, "HOST_OBSERVATION_REQUIRED"),
                ("NOT_LISTED", "NOT_LISTED", {}, "HOST_OBSERVATION_REQUIRED"),
                ("NOT_LISTED", "NOT_LISTED", {"service": "PRESENT"}, "SERVICE_REPORTED_PRESENT_NODE_MISSING"),
                ("LISTED", "LISTED", {"node": "10:229", "open": "BLOCKED_EACCES"}, "ACCESS_DENIED"),
                ("LISTED", "LISTED", {"node": "10:229", "open": "OK"}, "OPEN_OK_NOT_ACCEPTANCE"),
            ):
                with self.subTest(name=name, expected=expected), \
                     patch.object(d, "kernel_listing", side_effect=[misc, module]):
                    self.assertEqual(d.visibility({**base, **changes})["visibility"], expected)


class Upgrade(unittest.TestCase):
    def test_exact_anchor(self):
        with self.assertRaises(ValueError):
            u.candidate(AGENT.replace("def sandbox(work):", "def sandbox(other):"), ["fuse"], {"fuse": "10:229"})

    def test_only_device_phase(self):
        scope = {}
        exec(compile(u.candidate(AGENT, ["ntsync"], {"ntsync": "10:229"}), "<synthetic-agent>", "exec"), scope)
        self.assertNotIn("--dev-bind", scope["sandbox"](None))
        with patch.object(Path, "lstat", return_value=NODE):
            command = scope["sandbox"](None, True)
        self.assertEqual(command[command.index("--dev-bind")+1:command.index("--dev-bind")+3],
                         ["/dev/ntsync", "/dev/ntsync"])
        self.assertNotIn("/dev/fuse", command)
        self.assertIn("ALL", command)
        self.assertEqual(scope["PROFILES"]["full"][-1], ("devices", ["check-lab-kernel-devices"]))

    def test_missing_not_bound(self):
        scope = {}
        exec(compile(u.candidate(AGENT, ["fuse"], {"fuse": "10:229"}), "<synthetic-agent>", "exec"), scope)
        with patch.object(Path, "lstat", side_effect=FileNotFoundError):
            command = scope["sandbox"](None, True)
        self.assertNotIn("--dev-bind", command)
        self.assertIn("ABSENT", command)

    def test_unregistered_or_changed_node(self):
        for identity in ({}, {"fuse": "invalid"}, {"fuse": "-1:229"}):
            with self.assertRaises(ValueError):
                u.candidate(AGENT, ["fuse"], identity)
        scope = {}
        exec(compile(u.candidate(AGENT, ["fuse"], {"fuse": "10:228"}), "<synthetic-agent>", "exec"), scope)
        with patch.object(Path, "lstat", return_value=NODE):
            command = scope["sandbox"](None, True)
        self.assertNotIn("--dev-bind", command)
        self.assertIn("REJECTED", command)

    def test_dropin(self):
        config = u.dropin(["fuse", "ntsync", "sda"])
        self.assertIn("PrivateDevices=yes", config)
        self.assertIn("NoNewPrivileges=yes", config)
        self.assertIn("DevicePolicy=closed", config)
        self.assertIn("DeviceAllow=/dev/fuse rw", config)
        self.assertIn("DeviceAllow=/dev/ntsync rw", config)
        self.assertNotIn("sda", config)
        self.assertNotIn("Capability", config)


if __name__ == "__main__":
    unittest.main()
