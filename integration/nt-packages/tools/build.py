#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build actual host adapters, grouped into per-domain archives. No missing-library stubs."""
import argparse, json, os, shlex, subprocess, sys
from pathlib import Path
R=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser();p.add_argument('--require-all',action='store_true');p.add_argument('--test',action='store_true');p.add_argument('--build-dir',default='build');a=p.parse_args()
B=(R/a.build_dir).resolve();B.mkdir(parents=True,exist_ok=True)
cc=shlex.split(os.environ.get('CC','cc')); ar=shlex.split(os.environ.get('AR','ar')); cflags=shlex.split(os.environ.get('CFLAGS','-O2 -g'))
mods=json.loads((R/'modules.json').read_text()); groups={}; flags=[]; available=[]; missing=[]; errors=[]
def run(cmd): subprocess.run(cmd,check=True,cwd=R)
def pc(args): return shlex.split(subprocess.check_output(['pkg-config',*args],text=True).strip())
for m in mods:
    pc_names=(m['pkg_config'] or '').split(); name=m['name']; package=m['package']
    if pc_names and subprocess.run(['pkg-config','--exists',*pc_names]).returncode:
        missing.append({'name':name,'package':package,'reason':'pkg-config: '+m['pkg_config']});print('SKIP',package,name,'missing',m['pkg_config'],flush=True);continue
    cf=pc(['--cflags',*pc_names]) if pc_names else []; lf=pc(['--libs',*pc_names]) if pc_names else []
    out=B/package/(name+'.o');out.parent.mkdir(exist_ok=True)
    try: run([*cc,'-std=c17','-Wall','-Wextra','-Wpedantic','-Werror','-fPIC',*cflags,'-Iinclude',*cf,'-c',m['path'],'-o',str(out)])
    except subprocess.CalledProcessError: errors.append(name);continue
    available.append(m);groups.setdefault(package,[]).append(out);flags.extend(lf);print('BUILD',package,name,flush=True)
report={'compiled':[m['name'] for m in available],'missing_dependencies':missing,'compile_errors':errors,'host_tests':'not run'}
(B/'build-report.json').write_text(json.dumps(report,indent=2)+'\n')
if errors or (a.require_all and missing): sys.exit(1)
all_objs=[]
for package,objects in groups.items():
    dest=B/('lib'+package.lower().replace('-','_')+'.a');dest.unlink(missing_ok=True);run([*ar,'rcs',str(dest),*map(str,objects)]);all_objs+=objects
# Use the C++ driver only if a library requires C++ runtime (SPIRV-Tools static builds).
run([*cc,'-shared','-Wl,--no-undefined','-o',str(B/'libntintegration.so'),*map(str,all_objs),*flags,'-lstdc++','-pthread'])
(B/'ntintegration-features.h').write_text('#pragma once\n'+''.join('#define NTI_HAVE_'+m['name'].upper()+' 1\n' for m in available))
if a.test:
    run([*cc,'-std=c17','-Wall','-Wextra','-Werror','-Iinclude','-I'+str(B),'tests/host_test.c','-L'+str(B),'-Wl,-rpath,'+str(B),'-lntintegration','-o',str(B/'host-test')]);run([str(B/'host-test')]);run([sys.executable,'tests/test_source_layout.py']);report['host_tests']='completed; see test output for SKIP and scope';(B/'build-report.json').write_text(json.dumps(report,indent=2)+'\n')
print('Compiled:',len(available),'Missing:',len(missing),'Errors:',len(errors))
