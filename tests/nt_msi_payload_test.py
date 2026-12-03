#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build a real CFB/MSI fixture via the distribution's msibuild.
No PE program or custom action executes on the host."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

TOOLS=Path(sys.argv.pop(1)).resolve()
REQUIRE='--require-msitools' in sys.argv
if REQUIRE: sys.argv.remove('--require-msitools')
AVAILABLE=all(Path('/usr/bin',n).is_file() for n in ('msiinfo','msibuild'))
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
        self.data=b'actual embedded MSI cabinet payload'
        self.sha=hashlib.sha256(self.data).hexdigest()
        file_entry=struct.pack('<IIHHHH',len(self.data),0,0,0,0,0x20)+b'Payload\0'
        offset=36+8+len(file_entry)
        block=struct.pack('<IHH',0,len(self.data),len(self.data))+self.data
        header=struct.pack('<4sIIIIIBBHHHHH',b'MSCF',0,offset+len(block),0,44,0,3,1,1,1,0,0,0)
        cab=self.root/'payload.cab'
        cab.write_bytes(header+struct.pack('<IHH',offset,1,0)+file_entry+block)
        file=self.root/'File.idt'
        file.write_text('File\tComponent_\tFileName\tFileSize\tVersion\tLanguage\tAttributes\tSequence\n'
                        's72\ts72\tl255\ti4\tS72\tS20\tI2\ti2\n'
                        'File\tFile\n'
                        f'Payload\tComponent\tpayload.bin\t{len(self.data)}\t\t\t16384\t1\n')
        media=self.root/'Media.idt'
        media.write_text('DiskId\tLastSequence\tDiskPrompt\tCabinet\tVolumeLabel\tSource\n'
                         'i2\ti2\tL64\tS255\tS32\tS72\n'
                         'Media\tDiskId\n'
                         '1\t1\t\t#payload.cab\t\t\n')
        self.package=self.root/'fixture.msi'
        # Reopen the real database for each operation. Fedora's msibuild
        # crashed during the combined import/import/stream invocation.
        # Do not retry a partially modified database or skip acceptance.
        self.build_msi('import File', '-i', file)
        self.build_msi('import Media', '-i', media)
        self.build_msi('embed cabinet', '-a', 'payload.cab', cab)
        self.assertTrue(self.package.is_file())
        self.assertEqual(self.package.read_bytes()[:8], bytes.fromhex('d0cf11e0a1b11ae1'))
        self.package_sha=hashlib.sha256(self.package.read_bytes()).hexdigest()

    def build_msi(self, stage, *args):
        command=['/usr/bin/msibuild', str(self.package), *map(str,args)]
        result=subprocess.run(command, env=self.env, capture_output=True,
                              text=True, errors='replace', timeout=30)
        if result.returncode:
            # Print the failed operation instead of an opaque CalledProcessError.
            # Only fixture-generated paths/contents enter these messages.
            detail=(result.stdout+'\n'+result.stderr).replace(str(self.root),'<fixture>')
            self.fail(f'msibuild stage={stage!r} exit={result.returncode}: {detail[-3000:]}')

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
        tables={
          'Directory':('Directory\tDirectory_Parent\tDefaultDir','s72\tS72\tl255','Directory\tDirectory',
                       ['TARGETDIR\t\tSourceDir','ProgramFiles64Folder\tTARGETDIR\t.','INSTALLDIR\tProgramFiles64Folder\tDemo']),
          'Component':('Component\tComponentId\tDirectory_\tAttributes\tCondition\tKeyPath','s72\tS38\ts72\ti2\tS255\tS72','Component\tComponent',
                       ['Component\t\tINSTALLDIR\t256\t\tPayload']),
          'Feature':('Feature\tFeature_Parent\tTitle\tDescription\tDisplay\tLevel\tDirectory_\tAttributes','s38\tS38\tL64\tL255\tI2\ti2\tS72\ti2','Feature\tFeature',
                     ['Main\t\tDemo\t\t1\t1\tINSTALLDIR\t0']),
          'FeatureComponents':('Feature_\tComponent_','s38\ts72','FeatureComponents\tFeature_\tComponent_',['Main\tComponent']),
          'InstallExecuteSequence':('Action\tCondition\tSequence','s72\tS255\tI2','InstallExecuteSequence\tAction',
             [f'{name}\t\t{i*100}' for i,name in enumerate(('CostInitialize','FileCost','CostFinalize','InstallValidate',
                'InstallInitialize','ProcessComponents','InstallFiles','InstallFinalize'),1)])
        }
        for name,(columns,types,keys,rows) in tables.items():
            path=self.root/(name+'.idt');path.write_text('\n'.join([columns,types,keys,*rows])+'\n')
            self.build_msi('import '+name, '-i', path)
        self.package_sha=hashlib.sha256(self.package.read_bytes()).hexdigest()
        plan=json.loads(self.call('provision','plan-msi-standard','demo',*self.args()))
        self.assertEqual(plan['paths'],{'Payload':'Program Files/Demo/payload.bin'})
        result=json.loads(self.call('provision','install-msi-standard','demo',*self.args(),'--offline-confirm',
                                    '--new-app','standard','--msi-hash','Payload='+self.sha))
        self.assertTrue(result['standard_installfiles_committed'])
        self.assertFalse(result['msi_registered'])
        self.assertEqual((self.drive('standard')/'Program Files/Demo/payload.bin').read_bytes(),self.data)
        self.assertFalse(self.drive('demo').exists())

    def test_custom_action_table_rejected(self):
        table=self.root/'CustomAction.idt'
        table.write_text('Action\tType\tSource\tTarget\ns72\ti2\tS72\tS255\nCustomAction\tAction\n'
                         'DoNotExecute\t51\tPROPERTY\tvalue\n')
        self.build_msi('import CustomAction', '-i', table)
        self.package_sha=hashlib.sha256(self.package.read_bytes()).hexdigest()
        info=json.loads(self.call('provision','inspect-msi','demo',*self.args()))
        self.assertIn('CustomAction',info['unsupported_tables'])
        self.call('provision','install-msi-payload','demo',*self.args(),'--offline-confirm',
                  '--new-app','rejected','--msi-file',
                  'Payload=Program Files/Demo/payload.bin='+self.sha,code=2)
        self.assertFalse(self.drive('rejected').exists())


if __name__=='__main__': unittest.main()
