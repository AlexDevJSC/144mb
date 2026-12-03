#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Reproduce the external msibuild empty-stream bug and test a nonempty
bootstrap. Only locally constructed synthetic data, never guest packages."""
import argparse
import ctypes
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
from msi_fixture_support import NAMES, generate_fixture, digest, MAX_MSI
from native_msi_fixture import compound, encoded, END, FREE

def stream_sizes(path):
    """Independent bounded directory observation of tiny CFB v3 fixtures.
    No allocation based on declared stream length; no stream bytes read."""
    with path.open('rb') as f:raw=f.read(MAX_MSI+1)
    if not 512<=len(raw)<=MAX_MSI or len(raw)%512 or raw[:8]!=bytes.fromhex('d0cf11e0a1b11ae1'):
        raise ValueError('not bounded CFB')
    if struct.unpack_from('<H',raw,30)[0]!=9 or struct.unpack_from('<I',raw,44)[0]!=1:
        raise ValueError('unsupported diagnostic CFB geometry')
    def sector(i):
        if i>=len(raw)//512-1:raise ValueError('sector out of bounds')
        return raw[(i+1)*512:(i+2)*512]
    fat=struct.unpack('<128I',sector(struct.unpack_from('<I',raw,76)[0]))
    i=struct.unpack_from('<I',raw,48)[0];seen=set();result={}
    while i!=END:
        if i>=len(fat) or i in seen:raise ValueError('invalid directory chain')
        seen.add(i)
        data=sector(i)
        for at in range(0,512,128):
            e=data[at:at+128]
            if e[66]!=2:continue
            n=struct.unpack_from('<H',e,64)[0]
            if not 2<=n<=64 or n%2:raise ValueError('bad stream name')
            name=e[:n-2].decode('utf-16le')
            result[name]=struct.unpack_from('<Q',e,120)[0]
        i=fat[i]
    return result

def gsf_child_probe(path):
    """Executed in a separate process because the external library is
    under investigation. No preload, environment override or root."""
    gsf=ctypes.CDLL('libgsf-1.so.114')
    obj=ctypes.CDLL('libgobject-2.0.so.0')
    def bind(lib,name,args,result):
        f=getattr(lib,name);f.argtypes=args;f.restype=result;return f
    ptr=ctypes.c_void_p
    init=bind(gsf,'gsf_init',[],None)
    open_file=bind(gsf,'gsf_input_stdio_new',[ctypes.c_char_p,ptr],ptr)
    open_ole=bind(gsf,'gsf_infile_msole_new',[ptr,ptr],ptr)
    child=bind(gsf,'gsf_infile_child_by_name',[ptr,ctypes.c_char_p],ptr)
    size=bind(gsf,'gsf_input_size',[ptr],ctypes.c_int64)
    unref=bind(obj,'g_object_unref',[ptr],None)
    init();f=open_file(os.fsencode(path),None)
    if not f:raise RuntimeError('gsf cannot open control file')
    ole=open_ole(f,None)
    try:
        if not ole:raise RuntimeError('gsf cannot open CFB control')
        results={}
        for name in ('Nonempty','Empty'):
            p=child(ole,name.encode('ascii'))
            if p:
                results[name]={'opened':True,'size':size(p)}
                unref(p)
            else:results[name]={'opened':False}
        print(json.dumps(results),flush=True)
    finally:
        if ole:unref(ole)
        unref(f)

def run(args,env,timeout=30):
    return subprocess.run(args,env=env,capture_output=True,timeout=timeout)

def verify(root,env):
    """Read each real external output with the external reader and compare
    exact columns, primary keys, rows and CAB bytes to the authored inputs."""
    package=root/'fixture.msi'
    def info(*args):
        p=run(['/usr/bin/msiinfo',args[0],str(package),*args[1:]],env)
        if p.returncode or len(p.stdout)>MAX_MSI:
            raise RuntimeError('msiinfo verification failed '+str(args[0]))
        return p.stdout
    paths=sorted(root.glob('*.idt'))
    expected={p.stem for p in paths}
    actual=set(info('tables').decode().splitlines())-{'_SummaryInformation','_ForceCodepage','_Tables','_Columns'}
    if expected!=actual:raise ValueError('external table set differs from authored inputs')
    for path in paths:
        want=path.read_text().splitlines()
        got=info('export',path.stem).decode().splitlines()
        if len(got)<3 or got[0]!=want[0] or got[2]!=want[2] or sorted(got[3:])!=sorted(want[3:]):
            raise ValueError('external output differs from IDT '+path.stem)
    if info('extract','payload.cab')!=(root/'payload.cab').read_bytes():
        raise ValueError('external cabinet differs')
    if any(v==0 for v in stream_sizes(package).values()):
        raise ValueError('unexpected empty stream in completed synthetic MSI')
    return digest(package.read_bytes())

def experiment():
    with tempfile.TemporaryDirectory(prefix='msibuild-recovery-') as tmp:
        root=Path(tmp);home=root/'home';home.mkdir(mode=0o700)
        env={'HOME':str(home),'TMPDIR':str(root),'PATH':'/usr/bin:/bin','LC_ALL':'C.UTF-8'}
        control=root/'control.msi'
        control.write_bytes(compound({'Nonempty':b'x','Empty':b''},allow_empty=True))
        try:
            p=run([sys.executable,__file__,'--gsf-probe',str(control)],env)
            evidence={'exit':p.returncode,'result':json.loads(p.stdout) if p.returncode==0 else {},
                      'stderr':p.stderr.decode('utf-8','replace')[-600:]}
        except (OSError,ValueError,subprocess.SubprocessError) as e:
            evidence={'error':type(e).__name__}
        print('MSIBUILD_GSF_CONTROL '+json.dumps(evidence,ensure_ascii=True),flush=True)
        results={}
        # Raw and repaired paths each start from a fresh directory.
        for backend in ('system','system-seeded'):
            results[backend]={}
            for variant in NAMES:
                work=root/backend/variant
                try:
                    generate_fixture(work,variant,env,backend)
                    sha=verify(work,env)
                    outcome={'status':'PASS','sha256':sha}
                except (OSError,ValueError,RuntimeError,subprocess.SubprocessError) as e:
                    outcome={'status':'FAIL','detail':str(e).replace(str(root),'<fixture>')[-600:]}
                    try:
                        sizes=stream_sizes(work/'fixture.msi')
                        outcome['empty_streams']=[k for k,v in sizes.items() if not v]
                        outcome['known_empty_tables']=[t for t in ('_Tables','_Columns','_StringData') if sizes.get(encoded(t))==0]
                    except (OSError,ValueError,struct.error):pass
                results[backend][variant]=outcome['status']
                print('MSIBUILD_CASE '+json.dumps({'backend':backend,'variant':variant,**outcome},ensure_ascii=True),flush=True)
        raw=all(v=='PASS' for v in results['system'].values())
        seeded=all(v=='PASS' for v in results['system-seeded'].values())
        print('MSIBUILD_RECOVERY RAW='+str(int(not raw))+' SEEDED='+str(int(not seeded)),flush=True)
        # Repaired path itself must pass, not just raw or native generation.
        return 0 if seeded else 1

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--gsf-probe',type=Path)
    args=parser.parse_args()
    if args.gsf_probe:gsf_child_probe(args.gsf_probe)
    else:raise SystemExit(experiment())
