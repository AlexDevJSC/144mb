# SPDX-License-Identifier: MIT
import sys,tempfile,subprocess
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from source_layout import import_source,assemble,owner
assert owner('dlls/ntdll/unix/loader.c')=='NT-Core'
assert owner('dlls/winewayland.drv/window.c')=='NT-Desktop'
assert owner('dlls/d3d11/tests/d3d11.c')=='NT-QA'
assert owner('dlls/ws2_32/socket.c')=='NT-Network'
assert owner('server/object.c')=='NT-Core'
with tempfile.TemporaryDirectory() as d:
 p=Path(d);src=p/'src';src.mkdir()
 def git(*args):subprocess.run(['git','-C',str(src),*args],check=True,stdout=subprocess.DEVNULL)
 git('init','-q');git('config','user.name','NT test');git('config','user.email','test@example.invalid')
 paths={'dlls/ntdll/unix/loader.c':'core','dlls/ws2_32/socket.c':'network','server/object.c':'server','COPYING':'license fixture','configure':'configure fixture','dlls/ole32/comp.c':'COM','dlls/d3d11/tests/d3d11.c':'test fixture'}
 for name,data in paths.items():
  f=src/name;f.parent.mkdir(parents=True,exist_ok=True);f.write_text(data)
 (src/'configure').chmod(0o755);(src/'link').symlink_to('COPYING');git('add','.');git('commit','-qm','fixture')
 m=import_source('wine',src,'HEAD',p/'split');assert all(x['package']!='NT-Wine' for x in m['files']);assemble(p/'split',p/'build-tree')
 for name,data in paths.items():assert (p/'build-tree'/name).read_text()==data
 assert (p/'build-tree'/'configure').stat().st_mode&0o111
 assert (p/'build-tree'/'link').is_symlink()
 e=m['files'][0];(p/'split'/e['stored']).write_text('tampered')
 try:assemble(p/'split',p/'bad');raise AssertionError('tamper accepted')
 except ValueError:pass
print('PASS source layout, exact reassembly, license file, symlink, executable mode, tamper rejection (synthetic git source)')
