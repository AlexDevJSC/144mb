#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
import runpy
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from msi_fixture_support import NAMES,generate_fixture,load_bundle,unpack

ROOT=Path(__file__).resolve().parents[1]
CODE=runpy.run_path(str(ROOT/'integration/nt-packages/packages/NT-Application/integration/ntnative-provision'))
DB=CODE['NativeMsi']
REF=load_bundle(ROOT/'tests/reference/msi-reference.json')
CROSS='--cross-check-system' in sys.argv
if CROSS:sys.argv.remove('--cross-check-system')

class NativeReader(unittest.TestCase):
    def test_reference_and_independent_writer(self):
        for name in NAMES:
            with tempfile.TemporaryDirectory() as tmp:
                native=generate_fixture(Path(tmp),name,{},'native')
                a,b=DB(unpack(REF,name)),DB(native)
                self.assertEqual(set(a.tables),set(b.tables))
                for table in a.tables:
                    def rows(db):
                        lines=db.export(table).decode().splitlines()
                        return lines[0],sorted(lines[3:])
                    self.assertEqual(rows(a),rows(b),table)
                self.assertEqual(a.get(False,'payload.cab'),b.get(False,'payload.cab'))
                if CROSS:
                    p=Path(tmp)/'fixture.msi'
                    for raw,db in ((unpack(REF,name),a),(native,b)):
                        p.write_bytes(raw)
                        def call(*args):
                            proc=subprocess.run(['/usr/bin/msiinfo',args[0],str(p),*args[1:]],capture_output=True,timeout=20,check=True)
                            return proc.stdout
                        system_tables=set(call('tables').decode().splitlines())
                        self.assertTrue(set(db.tables)<=system_tables)
                        for table in db.tables:
                            lines=call('export',table).decode().splitlines()
                            self.assertEqual((lines[0],sorted(lines[3:])),rows(db),table)
                        self.assertEqual(call('extract','payload.cab'),db.get(False,'payload.cab'))

    def test_invalid_fat_and_header(self):
        raw=unpack(REF,'payload')
        for offset,value in ((44,0),(44,0xffffffff),(48,0xfffffffe),(56,1),(60,0xfffffffd),(64,0xffffffff),(68,0),(72,0xffffffff),(76,0xffffffff)):
            with self.subTest(offset=offset):
                bad=bytearray(raw);struct.pack_into('<I',bad,offset,value)
                with self.assertRaises(ValueError):DB(bad)
        for bad in (raw[:511],raw[:-1],b'\0'*len(raw)):
            with self.assertRaises(ValueError):DB(bad)

    def test_directory_cycles_or_orphans(self):
        raw=unpack(REF,'payload')
        first=struct.unpack_from('<I',raw,48)[0]
        for offset,value in ((76,0),(76,0xffffffff),(128+72,1)):
            bad=bytearray(raw);struct.pack_into('<I',bad,(first+1)*512+offset,value)
            with self.assertRaises(ValueError):DB(bad)

    def test_unknown_operations(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)/'fixture.msi';p.write_bytes(unpack(REF,'custom'))
            self.assertIn(b'CustomAction',CODE['msiinfo'](p,'tables'))
            with self.assertRaises(ValueError):CODE['msiinfo'](p,'exec')
            with self.assertRaises(ValueError):CODE['msiinfo'](p,'extract','payload.cab',limit=1)

if __name__=='__main__':unittest.main()
