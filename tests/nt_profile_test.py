#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
import concurrent.futures
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import tomllib
import unittest

TOOL, OPEN = map(lambda x: Path(x).resolve(), sys.argv[1:3]); del sys.argv[1:3]

class Profiles(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(); self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name); self.home = self.root / 'home'; self.home.mkdir()
        self.bin = self.root / 'bin'; self.bin.mkdir()
        self.tool = self.bin / TOOL.name; self.launcher = self.bin / OPEN.name
        for src, dst in ((TOOL,self.tool),(OPEN,self.launcher)):
            shutil.copyfile(src,dst); dst.chmod(0o755)
        runner = self.bin / 'pe-isolated-run'; runner.write_text('#!/bin/sh\nexit 37\n'); runner.chmod(0o755)
        self.exe = self.root / 'a b.exe'; self.exe.write_bytes(b'not executed')
        self.env = {'HOME':str(self.home),'PATH':os.environ['PATH'],'LC_ALL':'C.UTF-8'}
        self.catalog = self.home / '.config/nt-native-linux/apps'

    def run_tool(self,*args,expected=0,env=None):
        r = subprocess.run([str(self.tool),*map(str,args)],env=self.env if env is None else env,text=True,capture_output=True,timeout=10)
        self.assertEqual(r.returncode,expected,r.stderr); return r.stdout.strip()

    def create(self,ident='demo'):
        return self.run_tool('create',ident,self.exe,'--template','gaming')

    def test_create_clone_and_launch_plan(self):
        self.assertEqual(self.run_tool('list'),'')
        sha = self.create(); self.assertEqual(len(sha),64)
        d = tomllib.loads(self.run_tool('export','demo'))['nt']; self.assertTrue(d['performance']); self.assertEqual(d['io_priority'],2)
        self.assertEqual((self.catalog/'demo.toml').stat().st_mode & 0o777,0o600)
        self.run_tool('clone','demo','copy'); self.assertEqual(self.run_tool('list'),'copy\ndemo')
        self.assertEqual(tomllib.loads(self.run_tool('export','copy'))['nt']['app_id'],'copy')
        plan=json.loads(self.run_tool('doctor','demo')); self.assertEqual(plan['app_id'],'demo'); self.assertFalse(Path(plan['state_home']).exists())
        self.assertIn(' --profile demo',self.run_tool('desktop','demo'))

    def test_import_update_history_restore_remove(self):
        old = self.create(); cfg = self.root/'custom.toml'
        cfg.write_text('[nt]\napp_id="other"\nexe="a b.exe"\nargs=["a b", "$(touch nope)", "café", ""]\n')
        new=self.run_tool('update','demo',cfg); self.assertNotEqual(old,new)
        d=tomllib.loads(self.run_tool('export','demo'))['nt']; self.assertEqual(d['exe'],str(self.exe)); self.assertEqual(d['args'][2],'café')
        self.assertEqual(set(self.run_tool('history','demo').splitlines()),{old,new})
        self.run_tool('restore','demo',old); self.assertIn('performance = true',self.run_tool('export','demo'))
        state=self.home/'.local/state/nt-native-apps/demo'; state.mkdir(parents=True); (state/'save').write_text('kept')
        self.run_tool('remove','demo'); self.assertEqual(self.run_tool('list'),''); self.assertEqual((state/'save').read_text(),'kept')
        self.run_tool('restore','demo',new); self.assertIn('café',self.run_tool('export','demo'))
        self.run_tool('import','fresh',cfg); self.assertEqual(tomllib.loads(self.run_tool('export','fresh'))['nt']['app_id'],'fresh')

    def test_lutris_data_only_import(self):
        recipe=self.root/'lutris.json'
        recipe.write_text(json.dumps({'runner':'wine','script':{'game':{'exe':'$GAMEDIR/a b.exe','args':'--mode "a b" "$(touch nope)"'}}}))
        self.run_tool('import-lutris','lutris-game',recipe,'--game-dir',self.root)
        cfg=tomllib.loads(self.run_tool('export','lutris-game'))['nt']
        self.assertEqual(cfg['exe'],str(self.exe))
        self.assertEqual(cfg['args'],['--mode','a b','$(touch nope)'])
        self.assertEqual(cfg['store'],'lutris')
        for script in ({'game':{'exe':'$GAMEDIR/../outside.exe'}},
                       {'game':{'exe':'$GAMEDIR/a b.exe','prefix':'/tmp/wine'}},
                       {'game':{'exe':'$GAMEDIR/a b.exe'},'installer':[{'execute':'evil'}]},
                       {'game':{'exe':'$GAMEDIR/a b.exe'},'files':[{'download':'https://example.invalid'}]},
                       {'game':{'exe':'$GAMEDIR/a b.exe'},'wine':{'version':'external'}}):
            recipe.write_text(json.dumps({'runner':'wine','script':script}))
            self.run_tool('import-lutris','bad',recipe,'--game-dir',self.root,expected=2)
        self.assertEqual(self.run_tool('list'),'lutris-game')
        self.assertFalse((self.root/'nope').exists())
        recipe=self.root/'lutris.yaml'
        recipe.write_text('runner: wine\ngame:\n  exe: "$GAMEDIR/a b.exe"\n  args: ["--safe", "a b"]\n')
        self.run_tool('import-lutris','yaml-game',recipe,'--game-dir',self.root)
        cfg=tomllib.loads(self.run_tool('export','yaml-game'))['nt']
        self.assertEqual(cfg['args'],['--safe','a b'])
        for bad in ('game: &x {exe: "$GAMEDIR/a b.exe"}\nother: *x\n',
                    'game: {exe: "$GAMEDIR/a b.exe", exe: bad}\n',
                    'game: !!python/object/apply:os.system [id]\n'):
            recipe.write_text(bad)
            self.run_tool('import-lutris','bad-yaml',recipe,'--game-dir',self.root,expected=2)

    def test_invalid_and_corrupt(self):
        old=self.create(); self.run_tool('create','demo',self.exe,expected=2); self.run_tool('create','../escape',self.exe,expected=2)
        cfg=self.root/'bad.toml'; cfg.write_text('[nt]\napp_id="demo"\nexe="a b.exe"\nshare="/"\n'); self.run_tool('update','demo',cfg,expected=2)
        self.assertEqual(self.run_tool('history','demo'),old)
        (self.catalog/'.history/demo'/ (old+'.toml')).write_text('corrupt'); self.run_tool('restore','demo',old,expected=2)
        self.assertIn('performance = true',self.run_tool('export','demo'))
        self.run_tool('restore','demo','../bad',expected=2)

    def test_symlink_fifo_permissions_and_fs4(self):
        self.create(); file=self.catalog/'demo.toml'; file.unlink(); file.symlink_to(self.exe)
        self.run_tool('export','demo',expected=2); self.run_tool('create','demo',self.exe,expected=2)
        file.unlink(); os.mkfifo(file); self.run_tool('export','demo',expected=2); file.unlink()
        self.run_tool('create','demo',self.exe,env=dict(self.env,NT_FS_SUPERVISED='1'),expected=2)
        bad=self.home/'bad'; bad.mkdir(); bad.chmod(0o777)
        self.run_tool('create','demo',self.exe,env=dict(self.env,XDG_CONFIG_HOME=str(bad)),expected=2)
        link=self.home/'link'; link.symlink_to(bad,target_is_directory=True)
        self.run_tool('create','demo',self.exe,env=dict(self.env,XDG_CONFIG_HOME=str(link)),expected=2)

    def test_concurrent_create(self):
        def create(_):
            return subprocess.run([str(self.tool),'create','demo',str(self.exe)],env=self.env,capture_output=True,timeout=10).returncode
        with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
            codes=list(pool.map(create,range(8)))
        self.assertEqual(codes.count(0),1); self.assertEqual(codes.count(2),7)
        self.assertEqual(len(self.run_tool('history','demo').splitlines()),1)

if __name__=='__main__': unittest.main()
