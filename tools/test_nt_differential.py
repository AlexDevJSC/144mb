#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Comparator unit tests; candidate rows are synthetic and never runtime evidence."""
import collections
import copy
import json
from pathlib import Path
import tempfile
import unittest
from nt_differential import compare

REF=Path(__file__).resolve().parents[1]/"tests/reference/windows-26300-mutant-query.jsonl"

class Differential(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path=Path(self.temp.name)/"candidate.jsonl"
        self.header={"kind":"header","schema":2,"tool":"NT-Native-Differential",
                     "reference_version":"1.2-core","architecture":"AMD64",
                     "reference_windows_build":26300,"reference_token_elevated":0}
        self.cases=[]
        seen=collections.Counter()
        for line in REF.read_text().splitlines():
            row=json.loads(line)
            if row["kind"]=="case":
                row["occurrence"]=seen[row["id"]]
                seen[row["id"]]+=1
                self.cases.append(row)
    def write(self, cases=None, summary=None):
        cases=self.cases if cases is None else cases
        c=collections.Counter(row["status"] for row in cases)
        summary=summary or {"kind":"summary","cases":len(cases),"observed":c["OBSERVED"],
                             "errors":c["ERROR"],"skips":c["SKIP"],"missing":c["MISSING"]}
        self.path.write_text("\n".join(json.dumps(x) for x in [self.header,*cases,summary])+"\n")
    def test_exact(self):
        self.write()
        result=compare(REF,self.path)
        self.assertEqual(result["counts"]["PASS"],13)
        self.assertEqual(result["strict_percent"],100)
    def test_missing_and_partial_fail(self):
        cases=copy.deepcopy(self.cases[:5])
        cases[0]["ntstatus"]=0
        del cases[1]["raw"]
        cases[2]["status"]="MISSING"
        cases[3]["status"]="SKIP"
        self.write(cases)
        self.assertEqual(compare(REF,self.path)["counts"],
                         {"PASS":1,"PARTIAL":1,"FAIL":1,"MISSING":1,"UNTESTED":9})
    def test_wrong_profile(self):
        self.header["reference_token_elevated"]=1
        self.write()
        with self.assertRaises(ValueError): compare(REF,self.path)
    def test_duplicate(self):
        self.write(self.cases+[self.cases[0]])
        with self.assertRaises(ValueError): compare(REF,self.path)
    def test_missing_occurrence(self):
        del self.cases[0]["occurrence"]
        self.write()
        with self.assertRaises(ValueError): compare(REF,self.path)
    def test_invalid_summary(self):
        self.write(summary={"kind":"summary","cases":99})
        with self.assertRaises(ValueError): compare(REF,self.path)
    def test_wrong_input(self):
        self.cases[0]["capacity"]=1
        self.write()
        self.assertEqual(compare(REF,self.path)["counts"]["FAIL"],1)
    def test_partial_subset_occurrence(self):
        self.write([self.cases[8]])
        self.assertEqual(compare(REF,self.path)["counts"]["PASS"],1)
        self.assertEqual(compare(REF,self.path)["counts"]["UNTESTED"],12)

if __name__=="__main__":
    unittest.main()
