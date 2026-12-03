#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
import runpy
import struct
import tempfile
import unittest
from pathlib import Path
from msi_fixture_support import NAMES,generate_fixture,load_bundle,unpack

ROOT=Path(__file__).resolve().parents[1]
CODE=runpy.run_path(str(ROOT/'integration/nt-packages/packages/NT-Application/integration/ntnative-provision'))
DB=CODE['NativeMsi']
REF=load_bundle(ROOT/'tests/reference/msi-reference.json')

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

    def test_invalid_fat_and_header(self):
        raw=unpack(REF,'payload')
        for offset,value in ((44,0),(48,0xfffffffe),(56,1),(60,0xfffffffd),(68,0),(76,0xffffffff)):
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
