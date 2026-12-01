#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
import hashlib, pathlib, runpy, struct, sys, tempfile, unittest
API=runpy.run_path(str(pathlib.Path(sys.argv.pop(1)).resolve()))

def image(dll=False,machine=0x8664):
    # Header-only synthetic PE admission fixture; never executed.
    data=bytearray(512); data[:2]=b'MZ';struct.pack_into('<I',data,60,64)
    data[64:68]=b'PE\0\0';struct.pack_into('<HH',data,68,machine,1)
    struct.pack_into('<HHH',data,84,112,2|(0x2000 if dll else 0),0x20b)
    return bytes(data)

class Installer(unittest.TestCase):
    def test_hash_and_cleanup(self):
        with tempfile.TemporaryDirectory() as tmp:
            source=pathlib.Path(tmp)/'setup.exe'; source.write_bytes(image())
            digest=hashlib.sha256(source.read_bytes()).hexdigest()
            with API['verified_installer'](source,digest) as p:
                self.assertEqual(p.read_bytes(),source.read_bytes()); self.assertNotEqual(p,source)
                self.assertEqual(p.stat().st_mode&0o777,0o400)
                cmd=API['installer_command']('/trusted/ntnative-open',{'app_id':'demo','runtime':'a'*40},p,['/S','$(touch bad)'])
                self.assertEqual(cmd,['/trusted/ntnative-open','--app-id','demo','--runtime','a'*40,'--',str(p),'/S','$(touch bad)'])
            self.assertFalse(p.exists())
            with self.assertRaises(ValueError):
                with API['verified_installer'](source,'0'*64): pass
    def test_verified_sidecars(self):
        with tempfile.TemporaryDirectory() as tmp:
            source=pathlib.Path(tmp)/'setup.exe'; source.write_bytes(image())
            side=source.parent/'data.cab'; side.write_bytes(b'payload')
            digest=hashlib.sha256(source.read_bytes()).hexdigest()
            spec='data.cab='+hashlib.sha256(side.read_bytes()).hexdigest()
            with API['verified_installer'](source,digest,[spec]) as p:
                self.assertEqual((p.parent/'data.cab').read_bytes(),b'payload')
            self.assertFalse(p.parent.exists())
            for bad in ([spec,spec],['../data.cab='+spec.split('=')[1]],['data.cab='+'0'*64]):
                with self.assertRaises(ValueError):
                    with API['verified_installer'](source,digest,bad): pass
            side.unlink(); side.symlink_to(source)
            with self.assertRaises(OSError):
                with API['verified_installer'](source,digest,[spec]): pass
    def test_reviewed_lutris_task(self):
        import shlex
        recipe={'files':[{'setup':'N/A:Select local installer'}],
                'installer':[{'task':{'name':'wineexec','executable':'setup','args':'/S "a b"'}}]}
        translate=API['reviewed_lutris_install']
        self.assertEqual(translate(recipe,pathlib.Path('setup.exe'),shlex.split),['/S','a b'])
        for bad in ({'files':[{'setup':'https://example.invalid'}],'installer':recipe['installer']},
                    {'files':recipe['files'],'installer':[{'execute':'evil'}]},
                    {'files':recipe['files'],'installer':[{'task':{'name':'wineexec','executable':'other'}}]},
                    {'files':recipe['files'],'installer':[{'task':{'name':'wineexec','executable':'setup','prefix':'/tmp'}}]}):
            with self.assertRaises(ValueError): translate(bad,pathlib.Path('setup.exe'),shlex.split)
    def test_multi_lutris_plan(self):
        import shlex
        plan=API['reviewed_lutris_plan']({'files':[{'a':'N/A'},{'b':'N/A:Choose'}],
            'installer':[{'task':{'name':'wineexec','executable':'a'}},
                         {'task':{'name':'wineexec','executable':'b','args':'/S'}},
                         {'task':{'name':'wineexec','executable':'a','args':'/repair'}}]},lambda x: shlex.split(x) if isinstance(x,str) else x)
        self.assertEqual(plan,[('a',[]),('b',['/S']),('a',['/repair'])])
        files=API['local_lutris_files'](['a=/tmp/a.exe='+'a'*64,'b=/tmp/b.exe='+'b'*64],plan)
        self.assertEqual(set(files),{'a','b'})
        with self.assertRaises(ValueError): API['local_lutris_files'](['a=/tmp/a.exe='+'a'*64],plan)
    def test_locked_profile_cannot_silently_drop_policy(self):
        with self.assertRaises(ValueError):
            API['installer_command']('/trusted/ntnative-open',{'app_id':'demo','provider_lock':'1:fixture'},pathlib.Path('/tmp/setup.exe'),[])
    def test_reject_dll_x86_symlink(self):
        with tempfile.TemporaryDirectory() as tmp:
            source=pathlib.Path(tmp)/'setup.exe'
            for payload in (image(dll=True),image(machine=0x14c),b'x'*512):
                source.write_bytes(payload)
                with self.assertRaises(ValueError):
                    with API['verified_installer'](source,hashlib.sha256(payload).hexdigest()): pass
            link=pathlib.Path(tmp)/'link.exe';link.symlink_to(source)
            with self.assertRaises(OSError):
                with API['verified_installer'](link,'0'*64): pass
if __name__=='__main__': unittest.main()
