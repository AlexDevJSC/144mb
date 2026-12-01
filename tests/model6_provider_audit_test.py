#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
import importlib.util
from pathlib import Path
import unittest

spec = importlib.util.spec_from_file_location("stage", Path(__file__).resolve().parents[1] / "scripts/model6-provider-stage.py")
stage = importlib.util.module_from_spec(spec)
spec.loader.exec_module(stage)

class FamilyAudit(unittest.TestCase):
    def test_exact_exports_and_precedence(self):
        modules = {
            "dxgi.dll": {"exports": ["export\tname\tCreateFactory\t",
                                    "export\tordinal\t7\t",
                                    "export\tname\tAlias\tOTHER.Target"],
                         "imports": []},
            "d3d11.dll": {"exports": [], "imports": [
                "import\tDXGI.DLL\tname\tCreateFactory\tunresolved",
                "import\tdxgi.dll\tordinal\t7\tunresolved",
                "import\tdxgi.dll\tname\tAlias\tnative",
                "import\tdxgi.dll\tname\tcreatefactory\tnative",
                "import\tKERNEL32.dll\tname\tSleep\tnative",
                "import\tmissing.dll\tordinal\t1\tunresolved",
                "6 direct imports, 3 with native equivalents, 3 unresolved (2 by ordinal)",
            ]}
        }
        result = stage.audit_family(modules)
        self.assertEqual(len(result["sibling_direct_exports_found"]), 2)
        self.assertEqual(len(result["sibling_forwarders_unverified"]), 1)
        self.assertEqual(len(result["sibling_exports_missing"]), 1)
        self.assertEqual(len(result["native_direct_import_matches"]), 1)
        self.assertEqual(len(result["missing_native_or_external_edges"]), 1)
        self.assertFalse(result["family_direct_symbol_matches_complete"])
        self.assertFalse(result["family_imports_verified"])

    def test_static_success_is_not_admission(self):
        result = stage.audit_family({"dxgi.dll": {"exports": [], "imports": [
            "import\tkernel32.dll\tname\tSleep\tnative"]}})
        self.assertTrue(result["family_direct_symbol_matches_complete"])
        self.assertFalse(result["family_imports_verified"])
        self.assertFalse(result["dynamic_imports_verified"])

    def test_malformed_and_duplicate_records(self):
        for exports in (["bad"], ["export\tname\tFoo\t", "export\tname\tFoo\t"]):
            with self.assertRaises(RuntimeError):
                stage.audit_family({"dxgi.dll": {"exports": exports, "imports": []}})

if __name__ == "__main__":
    unittest.main()
