#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Import git-tracked upstream source at an exact commit; assign Wine files to NT domains.
No code conversion and no patching. Reassemble a coherent upstream build tree.
"""
import argparse, hashlib, json, os, shutil, subprocess, tempfile, tarfile
from pathlib import Path, PurePosixPath
R=Path(__file__).resolve().parents[1]
DLL_GROUPS={
 'NT-Core':'ntdll kernel32 kernelbase msvcrt ucrtbase vcruntime140 wow64 wow64cpu wow64win psapi version api-ms-win-core ext-ms-win-core',
 'NT-FileSystem':'mountmgr.sys fltmgr.sys ntfs.sys fastfat.sys cabinet',
 'NT-Io':'ntoskrnl.exe afd.sys ndis.sys',
 'NT-Security':'advapi32 bcrypt bcryptprimitives crypt32 cryptnet cryptui secur32 schannel ncrypt wintrust authz samlib netapi32',
 'NT-Registry':'regapi regedit.exe',
 'NT-Graphics':'d3d8 d3d9 d3d10 d3d10_1 d3d10core d3d11 d3d12 d3d12core dxgi ddraw wined3d winevulkan vulkan-1 opengl32 d3dcompiler d3dx8 d3dx9 d3dx10 d3dx11 dxcore dxva2',
 'NT-Desktop':'user32 gdi32 gdi32full win32u winex11.drv winewayland.drv winemac.drv shell32 shlwapi explorerframe comctl32 comdlg32 uxtheme imm32 dwmapi dwrite usp10 windowscodecs shcore',
 'NT-Audio':'xaudio2 xactengine dsound mmdevapi winealsa.drv winepulse.drv wineoss.drv winmm msacm32 avrt',
 'NT-Input':'dinput dinput8 xinput hid setupapi',
 'NT-Network':'ws2_32 wsock32 winhttp wininet dnsapi iphlpapi urlmon dhcpcsvc rasapi32',
 'NT-Components':'ole32 oleaut32 combase rpcrt4 propsys actxprxy msxml msxml2 msxml3 msxml4 msxml6',
 'NT-Multimedia':'mf mfplat mfreadwrite mfuuid winegstreamer quartz devenum amstream wmvcore mciavi32',
 'NT-Application':'msi appwiz.cpl fusion mscoree sxs',
 'NT-Services':'sechost svchost.exe wevtapi eventlog',
 'NT-Devices':'wineusb.sys winusb usbd.sys winebus.sys winspool.drv localspl spoolss cups.dll',
}
PROGRAM_GROUPS={
 'NT-Core': 'wine wine64 wineboot winedbg wineconsole wineserver rundll32',
 'NT-Registry':'reg regedit', 'NT-Services':'services sc svchost rpcss',
 'NT-Application':'msiexec uninstaller winecfg start cmd',
 'NT-Desktop':'explorer notepad control taskmgr', 'NT-Devices':'spoolsv',
}
def owner(path):
    p=PurePosixPath(path); parts=p.parts
    if not parts: raise ValueError(path)
    if parts[0]=='server':
        leaf=parts[-1].split('.')[0]
        if leaf in ('registry',):return 'NT-Registry'
        if leaf in ('file','directory','change','mailslot'):return 'NT-FileSystem'
        if leaf in ('security','token'):return 'NT-Security'
        if leaf in ('sock', 'socket', 'network'):return 'NT-Network'
        if leaf in ('async','completion','named_pipe','serial'):return 'NT-Io'
        if leaf in ('window','winstation','clipboard','queue','desktop','hook','atom','class'):return 'NT-Desktop'
        return 'NT-Core'
    if parts[0]=='loader':return 'NT-Core' 
    if parts[0]=='dlls' and len(parts)>1:
        name=parts[1]
        if len(parts)>2 and parts[2]=='tests':return 'NT-QA'
        if name in ('ntdll','kernelbase','kernel32','advapi32'):
            leaf=parts[-1].split('.')[0]
            if leaf in ('file','volume','directory','path','fileio'):return 'NT-FileSystem'
            if leaf in ('registry','reg','regapi'):return 'NT-Registry'
            if leaf in ('security','token','acl','privilege'):return 'NT-Security'
            if leaf in ('socket','sock','network'):return 'NT-Network' 
        for pkg,names in DLL_GROUPS.items():
            if name in names.split():return pkg
        for pkg,names in DLL_GROUPS.items():
            for n in names.split():
                if n in ('xaudio2','xactengine','xinput','d3dcompiler','d3dx8','d3dx9','d3dx10','d3dx11','msxml','api-ms-win-core','ext-ms-win-core') and name.startswith(n):return pkg
        if name.startswith(('api-ms-win-crt','vcruntime')):return 'NT-Core'
        return 'NT-API'
    if parts[0]=='programs' and len(parts)>1:
        for pkg,names in PROGRAM_GROUPS.items():
            if parts[1] in names.split():return pkg
        return 'NT-Application'
    if parts[0]=='fonts':return 'NT-Desktop'
    return 'NT-Build'
def git(src,*args):return subprocess.check_output(['git','-C',str(src),*args])
def safe_rel(s):
    p=PurePosixPath(s)
    if p.is_absolute() or '..' in p.parts or not p.parts:raise ValueError('Unsafe path '+s)
    return Path(*p.parts)
def digest(p):
    if p.is_symlink():return 'symlink:'+os.readlink(p)
    return hashlib.sha256(p.read_bytes()).hexdigest()
def copy(src,dst):
    dst.parent.mkdir(parents=True,exist_ok=True)
    if src.is_symlink():dst.symlink_to(os.readlink(src))
    else:shutil.copy2(src,dst)
def import_source(name,src,ref,out):
    out=Path(out).resolve();src=Path(src).resolve()
    if out.exists():raise FileExistsError(out)
    if src==out or src in out.parents:raise ValueError('Destination must be outside source checkout')
    catalog=json.loads((R/'upstream-sources.json').read_text());spec=catalog[name]
    sha=git(src,'rev-parse','--verify',ref+'^{commit}').decode().strip()
    remotes=subprocess.run(['git','-C',str(src),'remote','get-url','origin'],capture_output=True,text=True)
    with tempfile.TemporaryDirectory() as td:
        td=Path(td);archive=td/'source.tar'; raw=td/'raw';raw.mkdir()
        with archive.open('wb') as f:subprocess.run(['git','-C',str(src),'archive','--format=tar',sha],stdout=f,check=True)
        with tarfile.open(archive) as tf:tf.extractall(raw,filter='data')
        staging=td/'output';staging.mkdir();entries=[]
        for f in sorted(raw.rglob('*')):
            if not f.is_file() and not f.is_symlink():continue
            rel=f.relative_to(raw).as_posix(); pkg=owner(rel) if name=='wine' else spec['package']
            dest=Path('packages')/pkg/'upstream'/name/safe_rel(rel)
            copy(f,staging/dest);entries.append({'path':rel,'package':pkg,'stored':dest.as_posix(),'digest':digest(f),'mode':f.lstat().st_mode & 0o777})
        submodules=[]
        for entry in git(src,'ls-tree','-r','-z',sha).split(b'\0'):
            if entry.startswith(b'160000 '):submodules.append(entry.decode('utf-8','replace'))
        manifest={'name':name,'commit':sha,'origin':remotes.stdout.strip() if remotes.returncode==0 else None,'upstream_expected':spec['url'],'license_policy':spec['policy'],'files':entries,'submodules_not_imported':submodules}
        (staging/'source-lock.json').write_text(json.dumps(manifest,indent=2)+'\n')
        shutil.copytree(staging,out,symlinks=True)
    print(name,sha,len(entries),'files; submodules missing:',len(submodules))
    return manifest
def assemble(src,out):
    src=Path(src).resolve();out=Path(out).resolve();m=json.loads((src/'source-lock.json').read_text())
    if out.exists():raise FileExistsError(out)
    if m['submodules_not_imported']:raise ValueError('Submodule revisions not imported; build tree would be incomplete')
    if src==out or src in out.parents or out in src.parents:raise ValueError('Use disjoint paths')
    for e in m['files']:
        f=src/safe_rel(e['stored']);safe_rel(e['path'])
        if digest(f)!=e['digest']:raise ValueError('Modified source: '+e['path'])
    out.mkdir(parents=True)
    for e in m['files']:copy(src/safe_rel(e['stored']),out/safe_rel(e['path']))
    print('Reassembled',m['name'],m['commit'],len(m['files']),'files')
if __name__=='__main__':
 p=argparse.ArgumentParser();sub=p.add_subparsers(dest='cmd',required=True)
 i=sub.add_parser('import');i.add_argument('name');i.add_argument('checkout');i.add_argument('ref');i.add_argument('output')
 a=sub.add_parser('assemble');a.add_argument('source');a.add_argument('output')
 q=p.parse_args()
 if q.cmd=='import':import_source(q.name,q.checkout,q.ref,q.output)
 else:assemble(q.source,q.output)
