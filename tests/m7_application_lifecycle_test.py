#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Real PE lifecycle through installed-layout launcher; no mock runner."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

def main():
    build = Path(sys.argv[1]).resolve(strict=True)
    fixture = (build / "profile-fixture.exe").resolve(strict=True)
    failing = (build / "profile-fail-fixture.exe").resolve(strict=True)
    if os.geteuid() == 0:
        raise RuntimeError("run as normal user")
    if not shutil.which("bwrap") or subprocess.run(
        ["bwrap","--unshare-all","--ro-bind","/","--","/bin/true"],
        stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,timeout=10).returncode:
        print("BLOCKED: required Bubblewrap isolation unavailable",file=sys.stderr)
        return 77
    with tempfile.TemporaryDirectory(prefix="m7-app-") as tmp:
        root=Path(tmp)
        for d in ("home","state","config","package"):
            (root/d).mkdir(mode=0o700)
        exe=root/"package"/"setup.exe"
        shutil.copyfile(fixture,exe)
        bad_exe=root/"package"/"fail.exe"
        shutil.copyfile(failing,bad_exe)
        env={"HOME":str(root/"home"),"XDG_STATE_HOME":str(root/"state"),
             "XDG_CONFIG_HOME":str(root/"config"),"PATH":os.environ["PATH"],
             "LC_ALL":"C.UTF-8","SDL_VIDEODRIVER":"offscreen","SDL_FRAMEBUFFER_ACCELERATION":"0"}
        relative="Users/guest/AppData/Roaming/nt-native-profile-fixture.dat"
        def drive(ident):
            return root/"state"/"nt-native-apps"/ident/"nt-native-linux"/"C:"
        def call(name,*args,code=0):
            p=subprocess.run([str(build/("ntnative-"+name)),*map(str,args)],
                             env=env,cwd=root,capture_output=True,text=True,timeout=120)
            if p.returncode!=code:
                raise RuntimeError(f"{name} {args}: exit {p.returncode}, expected {code}\n{p.stdout}\n{p.stderr}")
            return p.stdout
        def content(ident,expected):
            assert (drive(ident)/relative).read_bytes()==expected,ident
        def install(ident,expected,code=0,source=exe):
            return call("provision","install-exe","seed","--file",source,
                        "--sha256",hashlib.sha256(source.read_bytes()).hexdigest(),
                        "--offline-confirm","--new-app",ident,
                        "--expect-file",relative+"="+hashlib.sha256(expected).hexdigest(),code=code)
        call("profile","create","seed",exe)
        call("session","run","seed")
        content("seed",b"P")
        # A successful PE exit alone must not publish a failed transaction.
        install("bad",b"incorrect",code=2)
        assert not drive("bad").parent.parent.exists()
        content("seed",b"P")
        # The second real PE writes the expected bytes and then returns 42.
        # Exit failure must prevent publication even if hashes would match.
        install("failed-after-write",b"PP",code=42,source=bad_exe)
        assert not drive("failed-after-write").parent.parent.exists()
        content("seed",b"P")
        result=json.loads(install("installed",b"PP"))
        assert result["app_id"]=="installed" and result["postconditions"]==1
        content("seed",b"P")
        content("installed",b"PP")
        recipe=root/"installer.yaml"
        recipe.write_text('runner: wine\nfiles:\n  - setup: "N/A:Select local installer"\ninstaller:\n  - task:\n      name: wineexec\n      executable: setup\n')
        result=json.loads(call("provision","install-lutris","seed","--recipe",recipe,"--file",exe,
                               "--sha256",hashlib.sha256(exe.read_bytes()).hexdigest(),
                               "--offline-confirm","--new-app","lutris-installed",
                               "--expect-file",relative+"="+hashlib.sha256(b"PP").hexdigest()))
        assert result["app_id"]=="lutris-installed"
        content("lutris-installed",b"PP")
        content("seed",b"P")
        multi=root/"multi.json"
        multi.write_text(json.dumps({"files":[{"first":"N/A:First"},{"second":"N/A:Second"}],
            "installer":[{"task":{"name":"wineexec","executable":"first"}},
                         {"task":{"name":"wineexec","executable":"second"}}]}))
        def multi_install(ident,second,expected,code=0):
            return call("provision","install-lutris","seed","--recipe",multi,
                        "--local-file","first="+str(exe)+"="+hashlib.sha256(exe.read_bytes()).hexdigest(),
                        "--local-file","second="+str(second)+"="+hashlib.sha256(second.read_bytes()).hexdigest(),
                        "--offline-confirm","--new-app",ident,
                        "--expect-file",relative+"="+hashlib.sha256(expected).hexdigest(),code=code)
        multi_install("multi-installed",exe,b"PPP")
        content("multi-installed",b"PPP")
        multi_install("multi-rollback",bad_exe,b"PPP",code=42)
        assert not drive("multi-rollback").parent.parent.exists()
        content("seed",b"P")
        call("profile","create","installed",exe)
        call("environment","backup","installed","checkpoint","--offline-confirm")
        call("environment","verify","checkpoint")
        call("environment","restore-new","checkpoint","restored","--offline-confirm")
        call("profile","create","restored",exe)
        call("session","run","restored")
        content("restored",b"PPP")
        content("installed",b"PP")
        content("seed",b"P")
        stats=json.loads(call("session","stats","restored"))
        assert stats["sessions"]==1
        print("PASS real isolated PE install, postcondition rollback, profile backup, restore and relaunch")
    return 0

if __name__=="__main__":
    sys.exit(main())
