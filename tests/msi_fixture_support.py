#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Real synthetic MSI fixtures; no installer code is executed."""
import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import platform
import resource
import shutil
import struct
import subprocess
import tempfile
import zlib

DATA=b'actual embedded MSI cabinet payload'
NAMES=('payload','standard','custom')
MAX_MSI=65536
MAGIC=bytes.fromhex('d0cf11e0a1b11ae1')

def digest(data):
    return hashlib.sha256(data).hexdigest()

def short_command(args):
    try:
        p=subprocess.run(args,capture_output=True,text=True,errors='replace',timeout=10,
                         env={'PATH':'/usr/bin:/bin','LC_ALL':'C.UTF-8'})
        return {'exit':p.returncode,'output':(p.stdout+p.stderr)[-1800:]}
    except (OSError,subprocess.TimeoutExpired) as e:
        return {'error':type(e).__name__}

def provider_identity():
    """Observe the actual fixed system paths and namespace view; no trust exception."""
    report={'euid':os.geteuid(),'egid':os.getegid(),'paths':{}}
    for path in ('/proc/self/uid_map','/proc/self/gid_map','/proc/sys/kernel/overflowuid'):
        try: report[Path(path).name]=Path(path).read_text()[:4096].strip()
        except OSError as e: report[Path(path).name]={'errno':e.errno}
    for path in ('/','/usr','/usr/bin','/usr/bin/msiinfo','/usr/bin/msibuild','/usr/lib64','/lib64'):
        try:
            p=Path(path);s=p.stat();ls=p.lstat()
            report['paths'][path]={'uid':s.st_uid,'gid':s.st_gid,
                'mode':oct(s.st_mode),'symlink':p.is_symlink(),
                'lstat_uid':ls.st_uid,'readonly':bool(os.statvfs(p).f_flag&os.ST_RDONLY),
                'writable':os.access(p,os.W_OK)}
        except OSError as e: report['paths'][path]={'errno':e.errno}
    return report

def diagnostics():
    # Report only selected process/cgroup memory fields; no environment,
    # credentials, mount paths or other users' process data.
    limits={}
    for name in ('AS','DATA','RSS','MEMLOCK','STACK','FSIZE','NOFILE','NPROC','CPU'):
        key='RLIMIT_'+name
        if hasattr(resource,key):
            limits[name]=list(resource.getrlimit(getattr(resource,key)))
    proc={}
    for filename,fields in (('/proc/self/status',('VmPeak','VmSize','VmRSS','VmData','VmSwap','Seccomp','NoNewPrivs')),
                            ('/proc/meminfo',('MemTotal','MemAvailable','SwapTotal','SwapFree'))):
        try:
            for line in Path(filename).read_text().splitlines():
                key,sep,value=line.partition(':')
                if sep and key in fields: proc[key]=value.strip()
        except OSError: pass
    cgroup={}
    # Resolve only the current cgroup under the normal cgroup2 mount.
    try:
        path=next(s.split(':',2)[2] for s in Path('/proc/self/cgroup').read_text().splitlines() if s.startswith('0::'))
        root=Path('/sys/fs/cgroup').resolve()
        current=(root/path.lstrip('/')).resolve()
        if not current.is_relative_to(root): raise ValueError('outside cgroup2')
        for n in ('memory.max','memory.high','memory.current','memory.swap.max','memory.events'):
            try: cgroup[n]=(current/n).read_text()[:1000].strip()
            except OSError: pass
    except (OSError,StopIteration,ValueError): pass
    versions={}
    if shutil.which('rpm'):
        versions['rpm']=short_command(['rpm','-q','msitools','libmsi1','libgsf','glib2'])
        for tool in ('msibuild','msiinfo'):
            versions[tool+'_owner']=short_command(['rpm','-qf','/usr/bin/'+tool])
    if shutil.which('dpkg-query'):
        versions['dpkg']=short_command(['dpkg-query','-W','msitools','libmsi*','libgsf*','libglib2.0*'])
    for tool in ('msibuild','msiinfo'):
        versions[tool]=short_command(['/usr/bin/'+tool,'--version'])
    if shutil.which('ldd'):
        versions['msibuild_libraries']=short_command(['ldd','/usr/bin/msibuild'])
    return {'kernel':platform.release(),'limits':limits,'memory':proc,'cgroup_memory':cgroup,'versions':versions}

def generate_fixture(root,variant,env,backend='system'):
    if variant not in NAMES: raise ValueError('unknown MSI fixture variant')
    root=Path(root)
    root.mkdir(mode=0o700,parents=True,exist_ok=True)
    package=root/'fixture.msi'
    if package.exists(): raise ValueError('refuse to overwrite existing fixture')
    idts=[];cabinets={}
    if backend not in ('system','native','system-seeded'): raise ValueError('unknown fixture generator')
    def build(stage,*args):
        if backend=='native':
            if args[0]=='-i': idts.append(args[1])
            elif args[0]=='-a': cabinets[args[1]]=args[2].read_bytes()
            else: raise ValueError('unsupported native fixture operation')
            return
        p=subprocess.run(['/usr/bin/msibuild',str(package),*map(str,args)],
                         env=env,capture_output=True,text=True,errors='replace',timeout=30)
        if p.returncode:
            detail=(p.stdout+'\n'+p.stderr).replace(str(root),'<fixture>')
            raise RuntimeError(f'msibuild stage={stage!r} exit={p.returncode}: {detail[-3000:]}')
    file_entry=struct.pack('<IIHHHH',len(DATA),0,0,0,0,0x20)+b'Payload\0'
    offset=36+8+len(file_entry)
    block=struct.pack('<IHH',0,len(DATA),len(DATA))+DATA
    header=struct.pack('<4sIIIIIBBHHHHH',b'MSCF',0,offset+len(block),0,44,0,3,1,1,1,0,0,0)
    cab=root/'payload.cab'
    cab.write_bytes(header+struct.pack('<IHH',offset,1,0)+file_entry+block)
    file=root/'File.idt'
    file.write_text('File\tComponent_\tFileName\tFileSize\tVersion\tLanguage\tAttributes\tSequence\n'
                    's72\ts72\tl255\ti4\tS72\tS20\tI2\ti2\n'
                    'File\tFile\n'
                    f'Payload\tComponent\tpayload.bin\t{len(DATA)}\t\t\t16384\t1\n')
    media=root/'Media.idt'
    media.write_text('DiskId\tLastSequence\tDiskPrompt\tCabinet\tVolumeLabel\tSource\n'
                     'i2\ti2\tL64\tS255\tS32\tS72\n'
                     'Media\tDiskId\n'
                     '1\t1\t\t#payload.cab\t\t\n')
    package=root/'fixture.msi'
    # The system backend opens the database per operation. The native
    # backend records the same logical inputs for independent generation.
    # Never retry a partially modified external database.
    if backend=='system-seeded':
        # Avoid msibuild's initial commit of an empty database. Seed ONLY
        # a distinguishable File row; msibuild must replace it and create
        # every other table and CAB itself. Never seed final payload data.
        from native_msi_fixture import database
        seed=root/'seed';seed.mkdir(mode=0o700)
        placeholder=seed/'File.idt'
        placeholder.write_text('\n'.join(file.read_text().splitlines()[:3])+\
                               '\nSeedOnly\tSeedOnly\tseed.bin\t1\t\t\t16384\t1\n')
        package.write_bytes(database([placeholder],{}))
    build('import File', '-i', file)
    build('import Media', '-i', media)
    build('embed cabinet', '-a', 'payload.cab', cab)
    if variant=='standard':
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
            path=root/(name+'.idt');path.write_text('\n'.join([columns,types,keys,*rows])+'\n')
            build('import '+name, '-i', path)
    elif variant=='custom':
        table=root/'CustomAction.idt'
        table.write_text('Action\tType\tSource\tTarget\ns72\ti2\tS72\tS255\nCustomAction\tAction\n'
                         'DoNotExecute\t51\tPROPERTY\tvalue\n')
        build('import CustomAction', '-i', table)
    if backend=='native':
        from native_msi_fixture import database
        package.write_bytes(database(idts,cabinets))
    data=package.read_bytes()
    if not MAGIC==data[:8] or not 512<=len(data)<=MAX_MSI:
        raise ValueError('invalid synthetic CFB/MSI fixture')
    return data

def unpack(bundle,variant):
    if variant not in NAMES or bundle.get('schema')!=1 or bundle.get('payload_sha256')!=digest(DATA):
        raise ValueError('invalid MSI reference profile')
    if set(bundle.get('fixtures',{}))!=set(NAMES):
        raise ValueError('invalid MSI reference variants')
    entry=bundle['fixtures'][variant]
    packed=entry['zlib_base64']
    if not isinstance(packed,str) or len(packed)>MAX_MSI*2:
        raise ValueError('invalid encoded fixture size')
    decoder=zlib.decompressobj()
    raw=decoder.decompress(base64.b64decode(packed,validate=True),MAX_MSI+1)
    if (len(raw)>MAX_MSI or not decoder.eof or decoder.unused_data or decoder.unconsumed_tail
            or len(raw)!=entry['bytes'] or raw[:8]!=MAGIC or digest(raw)!=entry['sha256']):
        raise ValueError('MSI fixture integrity mismatch')
    return raw

def load_bundle(path):
    raw=Path(path).read_bytes()
    if len(raw)>MAX_MSI*6: raise ValueError('oversized MSI reference manifest')
    bundle=json.loads(raw)
    for name in NAMES: unpack(bundle,name)
    return bundle

def reader_probe(bundle):
    # Independent provider check. The real runtime still enforces its own
    # msiinfo limits and integrity/path restrictions. Do not execute MSI.
    failures=[]
    with tempfile.TemporaryDirectory(prefix='msi-reader-') as tmp:
        root=Path(tmp);home=root/'home';home.mkdir(mode=0o700)
        env={'HOME':str(home),'PATH':'/usr/bin:/bin','LC_ALL':'C.UTF-8'}
        def run(*args):
            p=subprocess.run(['/usr/bin/msiinfo',*map(str,args)],
                             env=env,capture_output=True,timeout=20)
            if p.returncode:
                raise RuntimeError(f'msiinfo {args[0]} exit={p.returncode}: '
                                   +p.stderr.decode('utf-8','replace')[-1000:])
            if len(p.stdout)>MAX_MSI:
                raise ValueError('reader output exceeds fixture bound')
            return p.stdout
        for variant in NAMES:
            try:
                path=root/(variant+'.msi');path.write_bytes(unpack(bundle,variant))
                tables=set(run('tables',path).decode('utf-8').splitlines())
                expected={'File','Media'}
                if variant=='standard':
                    expected.update(('Directory','Component','Feature','FeatureComponents','InstallExecuteSequence'))
                elif variant=='custom': expected.add('CustomAction')
                if not expected.issubset(tables): raise ValueError('missing expected MSI tables')
                cab=run('extract',path,'payload.cab')
                if not cab.startswith(b'MSCF') or DATA not in cab:
                    raise ValueError('invalid extracted synthetic cabinet')
                print('MSI_READER '+variant+' PASS',flush=True)
            except (OSError,ValueError,RuntimeError,subprocess.SubprocessError) as e:
                failures.append(variant)
                print('MSI_READER '+variant+' FAIL '+str(e).replace(str(root),'<fixture>')[:1800],flush=True)
    return 1 if failures else 0

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mode',choices=('generate','diagnose','read'))
    parser.add_argument('--output',type=Path)
    parser.add_argument('--backend',choices=('system','native','system-seeded'),default='system')
    parser.add_argument('--reference-bundle',type=Path)
    args=parser.parse_args()
    if args.mode=='read':
        if not args.reference_bundle: parser.error('--reference-bundle required for read')
        return reader_probe(load_bundle(args.reference_bundle))
    evidence=diagnostics()
    print('MSI_ENV '+json.dumps(evidence,ensure_ascii=True),flush=True)
    print('MSI_PROVIDER_IDENTITY '+json.dumps(provider_identity(),ensure_ascii=True),flush=True)
    try:
        with tempfile.TemporaryDirectory(prefix='msi-generation-') as tmp:
            root=Path(tmp); home=root/'home';home.mkdir(mode=0o700)
            env={'HOME':str(home),'PATH':'/usr/bin:/bin','LC_ALL':'C.UTF-8'}
            variants=NAMES if args.mode=='generate' else ('payload',)
            fixtures={}
            for name in variants:
                data=generate_fixture(root/name,name,env,args.backend)
                fixtures[name]={'bytes':len(data),'sha256':digest(data),
                                'zlib_base64':base64.b64encode(zlib.compress(data,9)).decode('ascii')}
            if args.mode=='generate':
                if not args.output: raise ValueError('--output required for generate')
                rev=subprocess.check_output(['git','rev-parse','HEAD'],text=True,timeout=10).strip()
                bundle={'schema':1,'payload_sha256':digest(DATA),'generator_commit':rev,
                        'generator_environment':evidence,'generator_backend':args.backend,'fixtures':fixtures}
                args.output.parent.mkdir(parents=True,exist_ok=True)
                args.output.write_text(json.dumps(bundle,sort_keys=True,separators=(',',':'))+'\n',encoding='ascii')
                load_bundle(args.output)
            print('MSI_GENERATOR=PASS backend='+args.backend,flush=True)
            return 0
    except (OSError,RuntimeError,ValueError,subprocess.SubprocessError) as e:
        print('MSI_GENERATOR=FAIL '+str(e)[:3200],flush=True)
        return 1

if __name__=='__main__':
    raise SystemExit(main())
