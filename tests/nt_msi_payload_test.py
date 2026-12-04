#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Test the real MSI engine against live-generated or pinned CFB/MSI fixtures.
No PE program or custom action executes on the host."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from msi_fixture_support import DATA, digest, generate_fixture, load_bundle, unpack

TOOLS=Path(sys.argv.pop(1)).resolve()
REQUIRE='--require-msitools' in sys.argv
if REQUIRE: sys.argv.remove('--require-msitools')
REFERENCE=None
NATIVE='--native-fixtures' in sys.argv
if NATIVE: sys.argv.remove('--native-fixtures')
if '--reference-bundle' in sys.argv:
    i=sys.argv.index('--reference-bundle')
    if i+1>=len(sys.argv): raise SystemExit('missing reference bundle path')
    REFERENCE=load_bundle(sys.argv[i+1])
    del sys.argv[i:i+2]
AVAILABLE=NATIVE or all(Path('/usr/bin',n).is_file() for n in
              (('msiinfo',) if REFERENCE is not None else ('msiinfo','msibuild')))
if REQUIRE and not AVAILABLE: raise SystemExit('msitools is required for MSI acceptance')
if REQUIRE and os.geteuid()==0: raise SystemExit('run MSI acceptance as non-root')


@unittest.skipUnless(AVAILABLE and os.geteuid()!=0,'SKIP MSI tools or non-root user unavailable')
class MsiPayload(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name)
        self.home=self.root/'home';self.home.mkdir(mode=0o700)
        self.bin=self.root/'bin';self.bin.mkdir(mode=0o700)
        for name in ('open','profile','session','deps','environment','registry','provision'):
            target=self.bin/('ntnative-'+name)
            shutil.copyfile(TOOLS/target.name,target);target.chmod(0o755)
        self.env={'HOME':str(self.home),'PATH':'/usr/bin:/bin','LC_ALL':'C.UTF-8'}
        self.exe=self.root/'stub.exe';self.exe.write_bytes(b'not executed')
        self.call('profile','create','demo',self.exe)
        self.data=DATA
        self.sha=digest(DATA)

    def select_fixture(self,variant):
        self.package=self.root/'fixture.msi'
        if REFERENCE is None:
            data=generate_fixture(self.root/'generated',variant,self.env,'native' if NATIVE else 'system')
        else:
            data=unpack(REFERENCE,variant)
        self.package.write_bytes(data)
        self.package_sha=digest(data)

    def call(self,tool,*args,code=0):
        proc=subprocess.run([str(self.bin/('ntnative-'+tool)),*map(str,args)],
                            env=self.env,capture_output=True,text=True,timeout=40)
        self.assertEqual(proc.returncode,code,proc.stdout+proc.stderr)
        return proc.stdout

    def drive(self,app):
        return self.home/'.local/state/nt-native-apps'/app/'nt-native-linux'/'C:'

    def args(self):
        return ['--file',self.package,'--sha256',self.package_sha]

    def test_real_msi_inspect_and_publish(self):
        self.select_fixture('payload')
        info=json.loads(self.call('provision','inspect-msi','demo',*self.args()))
        self.assertEqual(info['files']['Payload']['size'],len(self.data))
        self.assertEqual(info['cabinet'],'payload.cab')
        self.assertFalse(info['custom_actions_executed'])
        self.assertFalse(self.drive('demo').exists())
        options=['install-msi-payload','demo',*self.args(),'--offline-confirm']
        self.call('provision',*options,'--new-app','bad','--msi-file',
                  'Payload=Program Files/Demo/payload.bin='+'0'*64,code=2)
        self.assertFalse(self.drive('bad').exists())
        self.call('provision',*options,'--new-app','escape','--msi-file',
                  'Payload=../payload.bin='+self.sha,code=2)
        self.assertFalse(self.drive('escape').exists())
        result=json.loads(self.call('provision',*options,'--new-app','installed','--msi-file',
                                   'Payload=Program Files/Demo/payload.bin='+self.sha))
        self.assertTrue(result['payload_installed'])
        self.assertFalse(result['msi_registered'])
        self.assertEqual((self.drive('installed')/'Program Files/Demo/payload.bin').read_bytes(),self.data)
        self.assertFalse(self.drive('demo').exists())
        self.call('provision',*options,'--new-app','installed','--msi-file',
                  'Payload=Program Files/Demo/payload.bin='+self.sha,code=2)

    def test_standard_directory_feature_and_sequence(self):
        self.select_fixture('standard')
        plan=json.loads(self.call('provision','plan-msi-standard','demo',*self.args()))
        self.assertEqual(plan['paths'],{'Payload':'Program Files/Demo/payload.bin'})
        result=json.loads(self.call('provision','install-msi-standard','demo',*self.args(),'--offline-confirm',
                                    '--new-app','standard','--msi-hash','Payload='+self.sha))
        self.assertTrue(result['standard_installfiles_committed'])
        self.assertFalse(result['msi_registered'])
        self.assertEqual((self.drive('standard')/'Program Files/Demo/payload.bin').read_bytes(),self.data)
        self.assertFalse(self.drive('demo').exists())

    def test_custom_action_table_rejected(self):
        self.select_fixture('custom')
        info=json.loads(self.call('provision','inspect-msi','demo',*self.args()))
        self.assertIn('CustomAction',info['unsupported_tables'])
        self.call('provision','install-msi-payload','demo',*self.args(),'--offline-confirm',
                  '--new-app','rejected','--msi-file',
                  'Payload=Program Files/Demo/payload.bin='+self.sha,code=2)
        self.assertFalse(self.drive('rejected').exists())


if __name__=='__main__': unittest.main()
