#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
import pathlib, runpy, sys, tempfile, unittest, tomllib

API=runpy.run_path(str(pathlib.Path(sys.argv.pop(1)).resolve()))
class WineRegistry(unittest.TestCase):
    def test_selected_conversion(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=pathlib.Path(tmp)/'user.reg'
            p.write_text(r'''WINE REGISTRY Version 2
#arch=win64
[Software\\Ignored] 123
"x"=hex(7):01
[Software\\Demo] 123
@="hello\\world"
"Count"=dword:ffffffff
"Blob"=hex:01,02,\
  03,04
[Software\\Demo\\Child] 456
"Name"="a\"b"
''', encoding='utf-8')
            converted=API['convert_wine'](p,'HKCU','Software\\Demo')
            v=tomllib.loads(converted)['values']
            self.assertEqual([x['value'] for x in v],['hello\\world',4294967295,'01020304','a"b'])
            rules=pathlib.Path(tmp)/'rules.toml'; rules.write_text(converted)
            self.assertEqual(len(API['rules'](rules)),4)
    def test_unsupported_duplicate_and_bad_header(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=pathlib.Path(tmp)/'user.reg'
            for body in ('"A"=hex(7):01','"A"=dword:00000001\n"a"=dword:00000001','"A"="bad\\x01"'):
                p.write_text('WINE REGISTRY Version 2\n[Software\\\\Demo] 1\n'+body+'\n')
                with self.assertRaises(ValueError): API['convert_wine'](p,'HKCU','Software\\Demo')
            p.write_text('REGEDIT4\n')
            with self.assertRaises(ValueError): API['convert_wine'](p,'HKCU','Software\\Demo')
if __name__=='__main__': unittest.main()
