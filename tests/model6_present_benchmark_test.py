#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
import importlib.util
from pathlib import Path
import unittest

spec=importlib.util.spec_from_file_location("benchmark",Path(__file__).resolve().parents[1]/"scripts/model6-present-benchmark.py")
bench=importlib.util.module_from_spec(spec)
spec.loader.exec_module(bench)

class Samples(unittest.TestCase):
    def test_matched(self):
        log="\n".join(f"NT-PRESENT-SAMPLE mode=direct width=1280 height=720 frame={i} ns={i*1000000}" for i in range(1,123))
        m=bench.summarize(log,"direct")
        self.assertEqual((m["samples"],m["p50_ms"],m["p95_ms"],m["p99_ms"]),(110,67,117,121))
        with self.assertRaises(ValueError): bench.summarize(log,"diagnostic-readback")
        with self.assertRaises(ValueError): bench.summarize(log.replace("frame=50 ","frame=49 "),"direct")
        with self.assertRaises(ValueError): bench.summarize(log.replace("height=720","height=719",1),"direct")

if __name__=="__main__":
    unittest.main()
