#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Synthetic log controls; real SDL is required by the Fedora workflow."""
import importlib.util
import os
from pathlib import Path
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location("m759", Path(__file__).resolve().parents[1] / "scripts/check-sdl-abi-ci.py")
m759 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m759)
CASES = "M752_DRIVER offscreen\n" + "".join(
    f"M752_CASE method={method} flipped={flip} iteration={iteration}\n"
    for method, flip, iteration in sorted(m759.CASES))
PASS = CASES + "M752_RESULT standalone PASS failures=0\n"
FAIL = CASES + "M752_FAIL line=69 same(&p,id,x,y,dir) SDL=\nM752_RESULT standalone FAIL failures=1\n"


class Acceptance(unittest.TestCase):
    def test_pass(self):
        for system in (True, False):
            self.assertEqual(m759.classify(0, PASS, system=system), "PASS")

    def test_known_defect_only_system(self):
        self.assertEqual(m759.classify(1, FAIL, system=True), "KNOWN_WHEEL_DEFECT")
        with self.assertRaises(ValueError):
            m759.classify(1, FAIL, system=False)

    def test_invalid_controls(self):
        for code, log in ((124, FAIL), (-11, FAIL), (2, FAIL), (1, PASS), (0, FAIL),
                          (1, FAIL.replace("failures=1", "failures=2")),
                          (1, FAIL.replace("same(&p,id,x,y,dir)", "seen==1")),
                          (1, FAIL.replace("M752_DRIVER offscreen", "M752_DRIVER dummy")),
                          (1, FAIL + "M752_RESULT standalone FAIL failures=1\n"),
                          (1, FAIL.replace("M752_CASE method=push flipped=1 iteration=1\n", "")),
                          (1, "M752_FAIL SDL_Init failed\n"),
                          (0, PASS + "ERROR: AddressSanitizer: heap-buffer-overflow\n"),
                          (1, FAIL + "runtime error: invalid shift\n")):
            with self.subTest(code=code, log=log), self.assertRaises(ValueError):
                m759.classify(code, log, system=True)

    def test_environment(self):
        with patch.dict(os.environ, {"LD_LIBRARY_PATH": "/bad", "LD_PRELOAD": "/bad.so",
                                    "LD_AUDIT": "/bad.so", "SDL_DYNAMIC_API": "/bad.so",
                                    "SDL3_DYNAMIC_API": "/bad.so", "NTSDL25_PROVIDER_DIR": "/bad"}):
            env = m759.clean_env()
            for key in ("LD_LIBRARY_PATH", "LD_PRELOAD", "LD_AUDIT", "SDL_DYNAMIC_API",
                        "SDL3_DYNAMIC_API", "NTSDL25_PROVIDER_DIR"):
                self.assertNotIn(key, env)
            self.assertEqual(env["SDL_VIDEODRIVER"], "offscreen")

    def test_wrong_provider(self):
        with patch.object(m759, "resolved_provider", return_value=Path("/wrong")), \
             patch.object(m759.subprocess, "run") as run, self.assertRaises(ValueError):
            m759.run_case(Path("/probe"), {}, Path("/expected"), system=False, mode="plain")
        run.assert_not_called()


if __name__ == "__main__":
    unittest.main()
