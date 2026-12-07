#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Regression for argument construction and failure reporting; real isolation
is separately required by check-m7-app-lifecycle."""
import contextlib
import errno
import io
import os
from pathlib import Path
import tempfile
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

class PrivateProvider(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.build = Path(self.temp.name)
        self.provider = self.build / "nt-sdl25"
        self.provider.mkdir(mode=0o700)
        self.library = self.provider / "libSDL2-2.0.so.0"
        self.library.write_bytes(b"synthetic only")
        self.library.chmod(0o600)

    def test_explicit_mode_and_clean_path(self):
        with patch.dict(os.environ, {"LD_LIBRARY_PATH": "/untrusted:/other",
                                    "LD_PRELOAD": "/untrusted.so"}):
            self.assertEqual(fixture.private_provider_env(self.build, False), {})
            self.assertEqual(fixture.private_provider_env(self.build, True),
                             {"LD_LIBRARY_PATH": str(self.provider)})

    def test_missing_library(self):
        self.library.unlink()
        with self.assertRaises(FileNotFoundError):
            fixture.private_provider_env(self.build, True)

    def test_writable_library_and_directory(self):
        self.library.chmod(0o666)
        with self.assertRaises(RuntimeError):
            fixture.private_provider_env(self.build, True)
        self.library.chmod(0o600)
        self.provider.chmod(0o777)
        with self.assertRaises(RuntimeError):
            fixture.private_provider_env(self.build, True)

    def test_symlink_library_and_directory(self):
        self.library.unlink()
        self.library.symlink_to("/usr/bin/true")
        with self.assertRaises(RuntimeError):
            fixture.private_provider_env(self.build, True)
        self.library.unlink()
        real = self.build / "other"
        self.provider.rename(real)
        self.provider.symlink_to(real, target_is_directory=True)
        with self.assertRaises(RuntimeError):
            fixture.private_provider_env(self.build, True)

    def test_host_and_worker_evidence(self):
        host = f"NTSDL25 host-provider={self.provider}/libSDL2-2.0.so.0 mode=offline-build"
        worker = "NTSDL25 worker-provider=/ntnative/lib/nt-native-linux/sdl25/libSDL2-2.0.so.0"
        fixture.verify_private_provider(host + "\n" + worker, str(self.provider))
        for stderr in (host, worker, host + "\nNTSDL25 worker-provider=/usr/lib64/libSDL2-2.0.so.0",
                       host + "\n" + worker + "\nNTSDL25 worker-provider=/wrong",
                       host.replace("offline-build", "user-install") + "\n" + worker):
            with self.subTest(stderr=stderr), self.assertRaises(RuntimeError):
                fixture.verify_private_provider(stderr, str(self.provider))


if __name__=="__main__":unittest.main()
