#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Regression for argument construction and failure reporting; real isolation
is separately required by check-m7-app-lifecycle."""
import contextlib
import errno
import io
import subprocess
import unittest
from unittest.mock import patch
import m7_application_lifecycle_test as fixture

class Preflight(unittest.TestCase):
    def test_exact_bind_pairs(self):
        smoke,core=fixture.preflight_commands()
        self.assertEqual(smoke,["/usr/bin/bwrap","--unshare-all","--ro-bind","/","/","--","/bin/true"])
        for flag in ("--unshare-all","--clearenv","--new-session","--as-pid-1","--proc","--dev"):
            self.assertIn(flag,core)
        for i,arg in enumerate(core):
            if arg in ("--ro-bind","--ro-bind-try"):
                self.assertEqual(core[i+1],core[i+2])
        self.assertEqual(core[-2:],["--","/usr/bin/true"])
        self.assertNotIn("--share-net",core)

    def test_failed_probe_never_passes(self):
        for exits in ((0,0),(1,0),(0,1),(None,0),(0,None)):
            with self.subTest(exits=exits),patch.object(fixture.os,"access",return_value=True), \
                 patch.object(fixture,"probe",side_effect=[{"exit":x} for x in exits]), \
                 contextlib.redirect_stdout(io.StringIO()),contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(fixture.isolation_preflight(),exits==(0,0))

    def test_missing_executable(self):
        with patch.object(fixture.os,"access",return_value=False), \
             patch.object(fixture,"probe") as run,contextlib.redirect_stderr(io.StringIO()):
            self.assertFalse(fixture.isolation_preflight())
            run.assert_not_called()

    def test_timeout_and_oserror(self):
        for exc,error in ((subprocess.TimeoutExpired(["bwrap"],10),"timeout"),
                          (OSError(errno.EACCES,"denied"),"PermissionError")):
            with patch.object(fixture.subprocess,"run",side_effect=exc):
                self.assertEqual(fixture.probe(["bwrap"])["error"],error)

    def test_sanitized_stderr(self):
        p=subprocess.CompletedProcess([],1,stderr=b"bad \x1b[31m mount")
        with patch.object(fixture.subprocess,"run",return_value=p):
            r=fixture.probe(["bwrap"])
        self.assertEqual(r["exit"],1)
        self.assertNotIn("\x1b",r["stderr"])
        self.assertIn("mount",r["stderr"])

if __name__=="__main__":unittest.main()
