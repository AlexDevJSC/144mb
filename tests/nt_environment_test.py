#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
import fcntl
import hashlib
import struct
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

TOOLS=Path(sys.argv.pop(1)).resolve()
PROBE=None
if len(sys.argv)>1 and sys.argv[1].startswith("--probe="):
    PROBE=Path(sys.argv.pop(1).split("=",1)[1]).resolve()


@unittest.skipIf(os.geteuid()==0,"host tools reject root; run regression as unprivileged user")
class Environment(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(); self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name); self.home=self.root/'home'; self.home.mkdir(mode=0o700)
        self.bin=self.root/'bin'; self.bin.mkdir()
        for name in ('open','profile','session','deps','environment','registry','provision'):
            shutil.copyfile(TOOLS/('ntnative-'+name),self.bin/('ntnative-'+name)); (self.bin/('ntnative-'+name)).chmod(0o755)
        runner=self.bin/'pe-isolated-run'; runner.write_text('#!/usr/bin/env python3\nimport os,json\nprint(json.dumps({"gpu":os.getenv("NT_HOST_GPU_PREFERENCE"),"dll":os.getenv("NT_HOST_DLL_NATIVE_ONLY")}))\n'); runner.chmod(0o755)
        self.env={'HOME':str(self.home),'PATH':os.environ['PATH'],'LC_ALL':'C.UTF-8'}
        self.exe=self.root/'test.exe'; self.exe.write_bytes(b'not executed')
        self.rules=self.root/'rules.toml'; self.rules.write_text('schema=1\n[[values]]\nhive="HKCU"\nkey="Software\\\\Demo"\nname="Text"\ntype="sz"\nvalue="hola"\n[[values]]\nhive="HKLM"\nkey="Software"\nname="Number"\ntype="dword"\nvalue=4294967295\n[[values]]\nhive="HKCU"\nkey=""\nname=""\ntype="binary"\nvalue="00aaff"\n')
        self.state=self.home/'.local/state'; self.config=self.home/'.config'
    def call(self,tool,*args,code=0,env=None):
        p=subprocess.run([str(self.bin/('ntnative-'+tool)),*map(str,args)],env=env or self.env,text=True,capture_output=True,timeout=12)
        self.assertEqual(p.returncode,code,p.stderr+' '+p.stdout); return p.stdout
    def drive(self,app): return self.state/'nt-native-apps'/app/'nt-native-linux'/'C:'
    def reg(self,action,app='demo',*args,code=0,env=None): return self.call('registry',action,'--app-id',app,'--rules',self.rules,*args,code=code,env=env)
    def test_registry_and_provision(self):
        p=json.loads(self.reg('plan')); self.assertEqual([x['status'] for x in p],['missing']*3); self.assertFalse(self.state.exists())
        self.reg('verify',code=1)
        self.reg('apply','demo','--offline-confirm'); drive=self.drive('demo')
        self.assertEqual((drive/'Registry/HKCU/Software/Demo/Text.sz').read_bytes(),b'hola')
        self.assertEqual((drive/'Registry/HKLM/Software/Number.dword').read_bytes(),b'4294967295')
        self.assertEqual((drive/'Registry/HKCU/.bin').read_bytes(),b'\0\xaa\xff')
        if PROBE is not None:
            p=subprocess.run([str(PROBE),str(drive)],env=self.env,text=True,capture_output=True,timeout=10)
            self.assertEqual(p.returncode,0,p.stderr+p.stdout)
        self.reg('verify'); self.reg('apply','demo','--offline-confirm')
        self.rules.write_text(self.rules.read_text().replace('hola','adios'))
        self.reg('apply','demo','--offline-confirm',code=2); self.reg('apply','demo','--offline-confirm','--replace')
        self.assertEqual((drive/'Registry/HKCU/Software/Demo/Text.sz').read_bytes(),b'adios')
        cfg=self.root/'demo.toml'; cfg.write_text(f'[nt]\napp_id="demo"\nexe={json.dumps(str(self.exe))}\nregistry_rules={json.dumps(str(self.rules))}\ngpu_preference="amd"\ndll_native_only=["example.dll"]\n')
        self.call('profile','import','demo',cfg)
        plan=json.loads(self.call('open','--plan','--profile','demo')); self.assertEqual(plan['gpu_preference'],'amd')
        self.assertEqual(json.loads(self.call('open','--profile','demo')),{'gpu':'amd','dll':'example.dll'})
        self.rules.write_text(self.rules.read_text().replace('adios','updated'))
        self.call('open','--profile','demo',code=2)
        self.call('provision','plan','demo'); self.call('provision','apply','demo','--offline-confirm',code=2)
        self.call('provision','apply','demo','--offline-confirm','--replace-registry'); self.reg('verify')
    def test_atomic_registry_transaction(self):
        self.reg('apply','demo','--offline-confirm')
        drive=self.drive('demo')
        text_file=drive/'Registry/HKCU/Software/Demo/Text.sz'
        number_file=drive/'Registry/HKLM/Software/Number.dword'
        original=self.rules.read_text()
        # A conflicting value in a later rule must not publish the first.
        self.rules.write_text(original.replace('hola','new').replace('type="dword"\nvalue=4294967295','type="sz"\nvalue="converted"'))
        self.reg('apply','demo','--offline-confirm','--replace',code=2)
        self.assertEqual(text_file.read_bytes(),b'hola')
        self.assertEqual(number_file.read_bytes(),b'4294967295')
        self.reg('apply','demo','--offline-confirm','--replace','--replace-type')
        self.assertEqual(text_file.read_bytes(),b'new')
        self.assertFalse(number_file.exists())
        self.assertEqual(number_file.with_suffix('.sz').read_bytes(),b'converted')
        self.reg('verify')
        self.assertFalse(list(drive.parent.glob('.registry-txn-*')))

    def test_installer_publish_new_only(self):
        self.reg('apply','demo','--offline-confirm')
        source=self.drive('demo')
        cfg=self.root/'demo.toml'
        cfg.write_text(f'[nt]\napp_id="demo"\nexe={json.dumps(str(self.exe))}\n')
        self.call('profile','import','demo',cfg)
        image=bytearray(512);image[:2]=b'MZ';struct.pack_into('<I',image,60,64)
        image[64:68]=b'PE\0\0';struct.pack_into('<HH',image,68,0x8664,1)
        struct.pack_into('<HHH',image,84,112,2,0x20b)
        installer=self.root/'setup.exe';installer.write_bytes(image)
        # Inert host fixture simulates writing installer output, never
        # executes the synthetic PE header.
        runner=self.bin/'pe-isolated-run'
        runner.write_text('#!/usr/bin/env python3\nimport os,sys\nfrom pathlib import Path\nc=Path(os.environ["XDG_STATE_HOME"])/"nt-native-linux"/"C:"\n(c/"installed.bin").write_bytes(b"new")\nsys.exit(9 if "--fail" in sys.argv else 0)\n')
        cmd=('install-exe','demo','--offline-confirm','--file',installer,'--sha256',hashlib.sha256(image).hexdigest())
        digest=hashlib.sha256(b'new').hexdigest()
        self.call('provision',*cmd,'--new-app','fail','--expect-file','installed.bin='+digest,'--argument=--fail',code=9)
        self.assertFalse(self.drive('fail').exists())
        self.call('provision',*cmd,'--new-app','bad','--expect-file','installed.bin='+'0'*64,code=2)
        self.assertFalse(self.drive('bad').exists())
        self.call('provision',*cmd,'--new-app','installed','--expect-file','installed.bin='+digest)
        self.assertEqual((self.drive('installed')/'installed.bin').read_bytes(),b'new')
        self.assertEqual((self.drive('installed')/'Registry/HKCU/Software/Demo/Text.sz').read_bytes(),b'hola')
        self.assertFalse((source/'installed.bin').exists())
        self.call('provision',*cmd,'--new-app','installed','--expect-file','installed.bin='+digest,code=2)


    def test_native_snapshot_metadata_and_quiescent_leases(self):
        import runpy
        api=runpy.run_path(str(self.bin/'ntnative-environment'))
        self.reg('apply','demo','--offline-confirm')
        drive=self.drive('demo')
        target=drive/'Long file name.dat';target.write_bytes(b'payload')
        rootfd=os.open(drive,os.O_RDONLY|os.O_DIRECTORY)
        try:key=api['dos83_key'](rootfd,target.name)
        finally:os.close(rootfd)
        alias=b'LONGFI~1.DAT\0'
        os.setxattr(target,key,alias)
        os.setxattr(target,'user.ntnative.dos83',alias)
        os.setxattr(target,'user.ntnative.winattrs',struct.pack('<I',0x22))
        os.setxattr(target,'user.ntnative.birthtime',struct.pack('<Q',123456))
        leases=drive/':ntnative-file-leases';leases.mkdir(mode=0o700)
        wal=leases/'dos83-rename-v1.wal';wal.touch(mode=0o600)
        gate=leases/'1-2';gate.write_bytes(struct.pack('<II',1,7));gate.chmod(0o600)
        self.call('environment','backup','demo','native','--offline-confirm')
        self.call('environment','verify','native')
        self.call('environment','restore-new','native','restored','--offline-confirm')
        dst=self.drive('restored');copy=dst/target.name
        self.assertEqual(copy.read_bytes(),b'payload')
        self.assertFalse((dst/leases.name).exists())
        self.assertTrue(leases.is_dir())
        dfd=os.open(dst,os.O_RDONLY|os.O_DIRECTORY)
        try:newkey=api['dos83_key'](dfd,copy.name)
        finally:os.close(dfd)
        self.assertNotEqual(key,newkey)
        self.assertEqual(os.getxattr(copy,newkey),alias)
        self.assertEqual(os.getxattr(copy,'user.ntnative.winattrs'),struct.pack('<I',0x22))
        self.assertEqual(os.getxattr(copy,'user.ntnative.birthtime'),struct.pack('<Q',123456))
        wal.write_bytes(b'pending')
        self.call('environment','backup','demo','pending','--offline-confirm',code=2)
        self.assertEqual(wal.read_bytes(),b'pending')
        wal.write_bytes(b'')
        gate.write_bytes(b'X'*8193)
        self.call('environment','backup','demo','disposition','--offline-confirm',code=2)
        gate.write_bytes(b'')
        extra=leases/'unexpected';extra.touch(mode=0o600)
        self.call('environment','backup','demo','unknown','--offline-confirm',code=2)
        extra.unlink()
        (drive/'data').mkdir(mode=0o700)
        (drive/'data'/leases.name).mkdir(mode=0o700)
        self.call('environment','backup','demo','nested','--offline-confirm',code=2)
        (drive/'data'/leases.name).rmdir()
        os.setxattr(target,'user.ntnative.security.sd',b'fake')
        self.call('environment','backup','demo','security','--offline-confirm',code=2)

    def test_native_snapshot_rejects_live_lease(self):
        self.reg('apply','demo','--offline-confirm')
        leases=self.drive('demo')/':ntnative-file-leases';leases.mkdir(mode=0o700)
        gate=leases/'1-2';gate.touch(mode=0o600)
        script='import fcntl,struct,sys; f=open(sys.argv[1],"r+b"); fcntl.fcntl(f,fcntl.F_OFD_SETLK,struct.pack("@hhqqi",fcntl.F_WRLCK,0,4096,1,0)); print("locked",flush=True); sys.stdin.read()'
        with subprocess.Popen([sys.executable,'-c',script,str(gate)],stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE,text=True) as child:
            try:
                self.assertEqual(child.stdout.readline().strip(),'locked')
                self.call('environment','backup','demo','live','--offline-confirm',code=2)
            finally:child.stdin.close();child.wait(timeout=5)

    def test_backup_restore_and_integrity(self):
        self.reg('apply','demo','--offline-confirm'); drive=self.drive('demo'); (drive/'data').mkdir(mode=0o700); (drive/'data/save').write_bytes(b'1234')
        self.call('environment','backup','demo','snap','--offline-confirm'); self.call('environment','verify','snap')
        (drive/'data/save').write_bytes(b'5678'); self.call('environment','restore-new','snap','restored','--offline-confirm')
        self.assertEqual((self.drive('restored')/'data/save').read_bytes(),b'1234'); self.assertEqual((drive/'data/save').read_bytes(),b'5678')
        self.call('environment','restore-new','snap','restored','--offline-confirm',code=2)
        saved=self.state/'nt-native-snapshots/snap/C:/data/save'; saved.write_bytes(b'bad')
        self.call('environment','verify','snap',code=2); self.call('environment','restore-new','snap','bad','--offline-confirm',code=2); self.assertFalse(self.drive('bad').exists())
    def test_refusals(self):
        self.reg('apply','demo','--offline-confirm'); drive=self.drive('demo')
        target=drive/'Registry/HKCU/Software/Demo/Text.sz'; os.link(target,drive/'hardlink')
        self.call('environment','backup','demo','bad','--offline-confirm',code=2); (drive/'hardlink').unlink()
        (drive/'link').symlink_to(self.exe); self.call('environment','backup','demo','bad','--offline-confirm',code=2); (drive/'link').unlink()
        os.setxattr(target,'user.ntnative.security.sd',b'fake'); self.call('environment','backup','demo','bad','--offline-confirm',code=2); self.reg('apply','demo','--offline-confirm',code=2); os.removexattr(target,'user.ntnative.security.sd')
        self.call('environment','backup','demo','bad','--offline-confirm',code=2,env=dict(self.env,NT_FS_SUPERVISED='1'))
        sessions=self.state/'nt-native-linux/sessions/demo'; fd=os.open(sessions,os.O_RDONLY|os.O_DIRECTORY)
        try:
            fcntl.flock(fd,fcntl.LOCK_EX); self.call('environment','backup','demo','bad','--offline-confirm',code=2); self.reg('apply','demo','--offline-confirm',code=2)
        finally: os.close(fd)
        self.assertFalse((self.state/'nt-native-snapshots/bad').exists())
        self.rules.write_text(self.rules.read_text().replace('Software\\\\Demo','..\\\\Demo')); self.reg('plan',code=2)
    def test_wine_data_only(self):
        wine=self.root/'wine'; wine.mkdir(mode=0o700); c=wine/'drive_c'; c.mkdir(mode=0o700); (c/'save.dat').write_bytes(b'save'); (wine/'user.reg').write_text('not imported'); (wine/'dosdevices').mkdir(); (wine/'dosdevices/c:').symlink_to(c)
        report=json.loads(self.call('environment','inspect-wine',wine)); self.assertFalse(report['wine_registry_imported'])
        self.call('environment','import-wine-files',wine,'wine-data','--offline-confirm'); self.assertEqual((self.drive('wine-data')/'save.dat').read_bytes(),b'save'); self.assertFalse((self.drive('wine-data')/'user.reg').exists())
        (c/'escape').symlink_to(self.exe); self.call('environment','import-wine-files',wine,'bad-wine','--offline-confirm',code=2)
        self.assertFalse(self.drive('bad-wine').exists())


if __name__=='__main__': unittest.main()
