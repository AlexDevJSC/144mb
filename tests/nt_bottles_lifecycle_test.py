#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
import json, os, shutil, struct, subprocess, sys, tempfile, time, unittest
from pathlib import Path
import runpy
from unittest.mock import patch
SRC=Path(sys.argv.pop(1)).resolve()
class Lifecycle(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory(); self.addCleanup(self.tmp.cleanup)
        self.root=Path(self.tmp.name); self.home=self.root/'home'; self.home.mkdir(); self.bin=self.root/'bin'; self.bin.mkdir()
        for name in ('ntnative-open','ntnative-profile','ntnative-session','ntnative-library'):
            shutil.copyfile(SRC/name,self.bin/name); (self.bin/name).chmod(0o755)
        self.runner=self.bin/'pe-isolated-run'; self.runner.write_text('#!/bin/sh\nexec /bin/sleep 1\n'); self.runner.chmod(0o755)
        self.audit=self.bin/'pe-import-audit'; self.audit.write_text('#!/bin/sh\nprintf "unresolved\\tfoo.dll\\tTest\\n"\nexit 1\n'); self.audit.chmod(0o755)
        self.exe=self.root/'test.exe'; self.exe.write_bytes(b'not executed'); self.env={'HOME':str(self.home),'PATH':os.environ['PATH'],'LC_ALL':'C.UTF-8'}
        self.call('profile','create','demo',self.exe)
    def call(self,tool,*args,code=0,env=None):
        p=subprocess.run([str(self.bin/('ntnative-'+tool)),*map(str,args)],env=env or self.env,capture_output=True,text=True,timeout=12); self.assertEqual(p.returncode,code,p.stderr); return p.stdout.strip()
    def start(self,*args):
        p=subprocess.Popen([str(self.bin/'ntnative-session'),'run','demo',*args],env=self.env,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL); self.addCleanup(self.cleanup,p); return p
    def cleanup(self,p):
        if p.poll() is None: p.terminate(); p.wait(timeout=6)
    def wait_active(self):
        for _ in range(50):
            if json.loads(self.call('session','status','demo'))['running']: return
            time.sleep(.03)
        self.fail('session not running')
    def test_atomic_publication_single_link_and_no_replace(self):
        api=runpy.run_path(str(self.bin/'ntnative-profile'))
        fd=os.open(self.root,os.O_RDONLY|os.O_DIRECTORY)
        self.addCleanup(os.close,fd)
        real_fsync=os.fsync
        observed=[]
        def inspect_sync(target):
            if target == fd and (self.root/'record').exists():
                info=os.stat('record',dir_fd=fd,follow_symlinks=False)
                observed.append(info.st_nlink)
                self.assertEqual(api['read'](fd,'record'),b'first')
            return real_fsync(target)
        # Observe the exact publication window before the directory sync.
        # Old link/unlink publication exposes st_nlink=2 here.
        with patch.object(os,'fsync',side_effect=inspect_sync):
            api['publish'](fd,'record',b'first')
        self.assertEqual(observed,[1])
        with self.assertRaises(FileExistsError):
            api['publish'](fd,'record',b'second')
        self.assertEqual(api['read'](fd,'record'),b'first')
        self.assertFalse(any(x.name.startswith('.tmp-') for x in self.root.iterdir()))
        os.link(self.root/'record',self.root/'alias')
        with self.assertRaises(ValueError):
            api['read'](fd,'record')
        (self.root/'alias').unlink()
        api['publish'](fd,'record',b'updated',replace=True)
        self.assertEqual(api['read'](fd,'record'),b'updated')
        real_fstat=os.fstat
        seen=[]
        def replace_before_fstat(opened):
            if not seen:
                api['publish'](fd,'record',b'new-inode',replace=True)
                seen.append(real_fstat(opened).st_nlink)
            return real_fstat(opened)
        with patch.object(os,'fstat',side_effect=replace_before_fstat):
            self.assertEqual(api['read'](fd,'record'),b'new-inode')
        self.assertEqual(seen,[0])
    def test_stats_and_queue(self):
        p=self.start(); self.wait_active(); self.call('session','run','demo',code=2)
        q=self.start('--queue-timeout','4'); self.assertEqual(p.wait(timeout=6),0); self.assertEqual(q.wait(timeout=6),0)
        r=json.loads(self.call('session','stats','demo')); self.assertEqual(r['sessions'],2); self.assertGreaterEqual(r['seconds'],2)
        h=json.loads(self.call('session','history','demo')); self.assertTrue(all(x['status']=='exited' and 'child_pid' not in x for x in h))
    def test_stop_and_failure(self):
        self.runner.write_text('#!/bin/sh\nexec /bin/sleep 20\n'); p=self.start(); self.wait_active(); self.call('session','stop','demo'); self.assertEqual(p.wait(timeout=6),143)
        self.runner.write_text('#!/bin/sh\nexit 37\n'); self.call('session','run','demo',code=37)
        h=json.loads(self.call('session','history','demo')); self.assertEqual({x['status'] for x in h},{'stopped','failed'})
    def test_checkpoint_bulk_library(self):
        old=self.call('profile','checkpoint','demo','stable'); self.call('profile','clone','demo','other'); self.call('profile','bulk-template','gaming','demo','other'); self.assertIn('io_priority',json.loads(self.call('profile','diff','demo',old))); self.call('profile','restore-label','demo','stable'); self.assertNotIn('io_priority',self.call('profile','export','demo')); self.assertIn('stable',self.call('profile','labels','demo')); self.assertIn('Icon=applications-games',self.call('profile','desktop','demo','--icon','applications-games')); self.call('profile','desktop','demo','--icon','bad\nExec=evil',code=2); desktop=Path(self.call('profile','desktop','demo','--track','--install')); self.assertIn('ntnative-session run demo',desktop.read_text()); self.call('profile','desktop','demo','--install',code=2)
        self.assertEqual({x['id'] for x in json.loads(self.call('library','list'))},{'demo','other'}); self.assertIn('cpus',json.loads(self.call('library','health')))
        self.call('profile','bulk-template','gaming','demo','missing',code=2); self.assertNotIn('io_priority',self.call('profile','export','demo'))
    def test_analysis_and_fs4(self):
        self.call('library','analyze',self.exe,code=2)
        h=bytearray(512); h[:2]=b'MZ'; struct.pack_into('<I',h,60,64); h[64:68]=b'PE\0\0'; struct.pack_into('<HH',h,68,0x8664,1); struct.pack_into('<HHH',h,84,240,2,0x20b); self.exe.write_bytes(h)
        a=json.loads(self.call('library','analyze',self.exe)); self.assertTrue(a['native_amd64_candidate']); self.assertEqual(a['audit_exit'],1)
        report=json.loads(self.call('library','diagnose','demo'))
        self.assertFalse(report['compatibility_verified'])
        self.assertEqual(report['checks']['launch_plan']['status'],'pass')
        self.assertEqual(report['checks']['import_audit']['status'],'incompatible_or_unresolved')
        self.assertEqual(report['checks']['provider_integrity']['status'],'not_configured')
        self.call('session','run','demo',code=2,env=dict(self.env,NT_FS_SUPERVISED='1'))
    def test_interrupted_recovery(self):
        self.runner.write_text('#!/bin/sh\nexec /bin/sleep 2\n'); p=self.start(); self.wait_active(); p.kill(); p.wait(); self.call('session','run','demo',code=2); time.sleep(2.1)
        self.runner.write_text('#!/bin/sh\nexit 0\n'); self.call('session','run','demo'); self.assertEqual(json.loads(self.call('session','stats','demo'))['interrupted'],1)
if __name__=='__main__': unittest.main()
