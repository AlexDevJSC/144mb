#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Explicit developer-only build/audit of a pinned graphics family; never installs or loads DLLs."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

FAMILY = (
    ("dxvk", "https://github.com/doitsujin/dxvk.git", "0cf05780abd7250c2cd713b7749cf32180157cf5",
     ("dxgi.dll", "d3d8.dll", "d3d9.dll", "d3d10core.dll", "d3d11.dll"), "LICENSE"),
    ("vkd3d-proton", "https://github.com/HansKristian-Work/vkd3d-proton.git", "81ac2f2cc689fe6b0b729bf4eebfc3580b4b4fb9",
     ("d3d12.dll", "d3d12core.dll"), "COPYING"),
)

def run(args, cwd, timeout=1800):
    return subprocess.check_output(args, cwd=cwd, text=True, stderr=subprocess.STDOUT, timeout=timeout)

def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--stage", type=Path, required=True)
    p.add_argument("--audit", type=Path, default=Path("build/pe-import-audit"))
    p.add_argument("--jobs", type=int, default=2)
    a = p.parse_args()
    if os.geteuid() == 0 or not 1 <= a.jobs <= 16:
        p.error("run as non-root; jobs must be 1..16")
    audit = a.audit.resolve(strict=True)
    if not audit.is_file() or not os.access(audit,os.X_OK): p.error('invalid native import auditor')
    a.stage.mkdir(mode=0o700, exist_ok=False)
    stage = a.stage.resolve()
    dlls = stage / "dlls"
    dlls.mkdir()
    report = {"schema": 1, "admitted": False, "runtime_execution_tested": False, "providers": {}, "dynamic_imports_verified": False, "family_imports_verified": False}
    def save():
        tmp = stage / "manifest.tmp"
        tmp.write_text(json.dumps(report, indent=2) + "\n")
        tmp.replace(stage / "manifest.json")
    save()
    for name, url, rev, files, license_name in FAMILY:
        entry = {"url": url, "revision": rev, "state": "BUILDING", "dlls": {}}
        report["providers"][name] = entry
        save()
        source, build, install = (stage / (name + suffix) for suffix in ("-src", "-build", "-install"))
        try:
            run(["git", "init", str(source)], stage)
            run(["git", "-c", "protocol.file.allow=never", "fetch", "--depth=1", url, rev], source)
            run(["git", "checkout", "--detach", "FETCH_HEAD"], source)
            if run(["git", "rev-parse", "HEAD"], source).strip() != rev:
                raise RuntimeError("revision mismatch")
            run(["git", "-c", "protocol.file.allow=never", "submodule", "update", "--init", "--recursive"], source)
            sub = run(["git", "submodule", "status", "--recursive"], source)
            if any(line.startswith(("-", "+", "U")) for line in sub.splitlines()):
                raise RuntimeError("unresolved submodule")
            entry["submodules"] = sub.splitlines()
            shutil.copyfile(source / license_name, stage / (name + "-license.txt"))
            entry["license_sha256"] = digest(stage / (name + "-license.txt"))
            (stage / (name + "-setup.log")).write_text(run(
                ["meson", "setup", str(build), str(source), "--cross-file", str(source / "build-win64.txt"),
                 "--buildtype", "release", "--prefix", str(install), "--bindir", "x64", "--libdir", "x64",
                 "--wrap-mode=nodownload"], stage))
            (stage / (name + "-build.log")).write_text(run(["meson", "compile", "-C", str(build), "-j", str(a.jobs)], stage))
            (stage / (name + "-install.log")).write_text(run(["meson", "install", "-C", str(build), "--no-rebuild"], stage))
            for dll in files:
                candidates = [x for x in install.rglob(dll) if x.is_file() and not x.is_symlink()]
                if len(candidates) != 1:
                    raise RuntimeError(f"expected exactly one installed {dll}, got {len(candidates)}")
                dest = dlls / dll
                if dest.exists():
                    raise RuntimeError(f"duplicate module authority: {dll}")
                shutil.copyfile(candidates[0], dest)
                proc = subprocess.run([str(audit), "--unresolved", str(dest)], capture_output=True, text=True, timeout=120)
                (stage / (dll + ".audit.log")).write_text(proc.stdout + proc.stderr)
                if proc.returncode not in (0, 1):
                    raise RuntimeError(f"invalid PE or audit failed: {dll}")
                entry["dlls"][dll] = {"sha256": digest(dest), "audit_exit": proc.returncode,
                                       "unresolved": proc.stdout.splitlines()}
            entry["state"] = "STAGED_NOT_ADMITTED"
        except (OSError, RuntimeError, subprocess.SubprocessError) as e:
            entry["state"] = "FAILED"
            entry["error"] = str(e)
            if isinstance(e, subprocess.CalledProcessError):
                (stage / (name + "-failure.log")).write_text(e.output or "")
                print((e.output or "")[-12000:], file=sys.stderr)
            save()
            raise
        save()
    # Sibling module names are not proof of actual exports or forwarders.
    module_names={dll for provider in report["providers"].values() for dll in provider["dlls"]}
    candidates,missing=[],[]
    for provider in report["providers"].values():
        for dll,entry in provider["dlls"].items():
            for line in entry["unresolved"]:
                fields=line.split("\t")
                if len(fields)!=3 or fields[0]!="unresolved": continue
                edge={"from":dll,"module":fields[1].lower(),"symbol":fields[2]}
                (candidates if edge["module"] in module_names else missing).append(edge)
    report["sibling_edges_unverified"]=candidates
    report["missing_native_or_external_edges"]=missing
    report["state"]="STAGED_NOT_ADMITTED"
    save()
    print(stage / "manifest.json")
    print("Staged only: no DLL has been admitted or executed; transitive licenses and ABI remain to be reviewed.")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
