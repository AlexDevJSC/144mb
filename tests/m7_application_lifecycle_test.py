#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Real PE lifecycle through installed-layout launcher; no mock runner."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tempfile


# Match the fixed executable used by pe_isolated_run.c. The legacy smoke
# check must provide both source and destination for --ro-bind.
BWRAP="/usr/bin/bwrap"

def preflight_commands():
    smoke=[BWRAP,"--unshare-all","--ro-bind","/","/","--","/bin/true"]
    # Independent diagnostic of the launcher's core mount configuration.
    # No PE, host profile, GPU, external shares or guest code in this probe.
    launcher=[BWRAP,"--die-with-parent","--unshare-all","--new-session","--as-pid-1",
              "--clearenv","--setenv","PATH","/usr/bin:/bin",
              "--ro-bind","/usr","/usr"]
    for path in ("/lib","/lib64"):
        if os.path.exists(path):
            launcher.extend(("--ro-bind",path,path))
    launcher.extend(("--ro-bind-try","/etc/fonts","/etc/fonts",
                     "--proc","/proc","--dev","/dev","--tmpfs","/tmp",
                     "--tmpfs","/game","--setenv","HOME","/game",
                     "--chdir","/game","--","/usr/bin/true"))
    return smoke,launcher

def probe(command):
    # Only fixed system paths and trusted /bin/true. Do not dump the
    # environment or guest output; redact home and cwd and control bytes.
    try:
        p=subprocess.run(command,stdout=subprocess.DEVNULL,stderr=subprocess.PIPE,
                         timeout=10)
        message=p.stderr[:2048].decode("utf-8","replace")
        for path in (os.environ.get("HOME"),os.getcwd()):
            if path and path!="/":
                message=message.replace(path,"<redacted>")
        message="".join(c if c.isprintable() or c in "\n\t" else "?" for c in message)
        return {"exit":p.returncode,"stderr":message[:1024]}
    except subprocess.TimeoutExpired:
        return {"exit":None,"error":"timeout"}
    except OSError as e:
        return {"exit":None,"error":type(e).__name__,"errno":e.errno}

def isolation_preflight():
    if not os.access(BWRAP,os.X_OK):
        print("BLOCKED: required Bubblewrap executable unavailable",file=sys.stderr)
        return False
    smoke,launcher=preflight_commands()
    simple=probe(smoke)
    core=probe(launcher)
    print("M7_BWRAP_PREFLIGHT "+json.dumps({"root_smoke":simple,"launcher_core":core},
                                          ensure_ascii=True),flush=True)
    if simple["exit"]!=0 or core["exit"]!=0:
        print("BLOCKED: required Bubblewrap isolation unavailable",file=sys.stderr)
        return False
    return True


def private_provider_env(build, enabled):
    """Select only the revision-local provider, never inherit host paths."""
    if not enabled:
        return {}
    provider = build / "nt-sdl25"
    library = provider / "libSDL2-2.0.so.0"
    for path, predicate in ((provider, stat.S_ISDIR), (library, stat.S_ISREG)):
        info = path.lstat()
        if (not predicate(info.st_mode) or info.st_uid not in (0, os.geteuid())
                or info.st_mode & 0o022):
            raise RuntimeError("untrusted build-local SDL provider")
    return {"LD_LIBRARY_PATH": str(provider)}


def verify_private_provider(stderr, provider):
    """Require actual host and worker evidence, not merely an env setting."""
    host = f"NTSDL25 host-provider={provider}/libSDL2-2.0.so.0 mode=offline-build"
    worker = "NTSDL25 worker-provider=/ntnative/lib/nt-native-linux/sdl25/libSDL2-2.0.so.0"
    lines = stderr.splitlines()
    for prefix, expected in (("NTSDL25 host-provider=", host),
                             ("NTSDL25 worker-provider=", worker)):
        observed = [line for line in lines if line.startswith(prefix)]
        if not observed or any(line != expected for line in observed):
            raise RuntimeError("M758 private SDL provider evidence missing or mismatched")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build")
    parser.add_argument("--build-private-sdl25", action="store_true")
    args = parser.parse_args()
    build = Path(args.build).resolve(strict=True)
    fixture = (build / "profile-fixture.exe").resolve(strict=True)
    failing = (build / "profile-fail-fixture.exe").resolve(strict=True)
    if os.geteuid() == 0:
        raise RuntimeError("run as normal user")
    if not isolation_preflight():
        return 77
    provider_env = private_provider_env(build, args.build_private_sdl25)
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
        env.update(provider_env)
        relative="Users/guest/AppData/Roaming/nt-native-profile-fixture.dat"
        def drive(ident):
            return root/"state"/"nt-native-apps"/ident/"nt-native-linux"/"C:"
        def call(name,*args,code=0):
            p=subprocess.run([str(build/("ntnative-"+name)),*map(str,args)],
                             env=env,cwd=root,capture_output=True,text=True,timeout=120)
            if p.returncode!=code:
                raise RuntimeError(f"{name} {args}: exit {p.returncode}, expected {code}\n{p.stdout}\n{p.stderr}")
            if provider_env and ((name == "session" and args[0] == "run") or
                                 (name == "provision" and args[0] in ("install-exe", "install-lutris"))):
                verify_private_provider(p.stderr, provider_env["LD_LIBRARY_PATH"])
                print(f"M758_PROVIDER {name} {args[0]} host=offline-build worker=private PASS", flush=True)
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
